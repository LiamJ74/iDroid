// SPDX-License-Identifier: GPL-3.0-or-later

// The file rules of a sandbox profile written in SBPL (the text sandbox-exec takes), as the
// Sandbox policy applies them to the process that enters it. Only file-read* and file-write*
// are evaluated: other operations (network, mach-lookup, process-exec, ...) are not enforced.
//
// Precedence, as measured with sandbox-exec on macOS: among the rules with filters, the last
// that matches decides; else the last rule without filters for that operation; else the last
// (allow default) / (deny default); else deny.
#pragma once

#include <regex.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace idroid::sandbox::sbpl {

enum Op : uint8_t { kRead = 1, kWrite = 2, kDefault = 4 };

struct Filter {
  enum Kind : uint8_t { kLiteral, kSubpath, kPrefix, kRegex } kind;
  std::string arg;
  std::shared_ptr<regex_t> re;
};

struct Rule {
  bool allow = false;
  uint8_t ops = 0;
  std::vector<Filter> filters;  // any one matching is enough; none: the rule is the operation's default
};

using Profile = std::vector<Rule>;

namespace detail {

struct Node {
  enum Kind : uint8_t { kList, kSymbol, kString, kRegex } kind = kList;
  std::string text;
  std::vector<Node> items;
};

inline void skip_space(const char*& p) {
  for (;;) {
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p;
    if (*p != ';') return;
    while (*p && *p != '\n') ++p;
  }
}

inline bool read_string(const char*& p, std::string* out) {
  ++p;  // opening quote
  for (; *p && *p != '"'; ++p) {
    if (*p == '\\' && p[1]) ++p;
    out->push_back(*p);
  }
  if (*p != '"') return false;
  ++p;
  return true;
}

inline bool read_node(const char*& p, Node* out, int depth) {
  skip_space(p);
  if (!*p || depth > 32) return false;
  if (*p == '(') {
    ++p;
    out->kind = Node::kList;
    for (;;) {
      skip_space(p);
      if (*p == ')') {
        ++p;
        return true;
      }
      Node child;
      if (!read_node(p, &child, depth + 1)) return false;
      out->items.push_back(std::move(child));
    }
  }
  if (*p == '"') {
    out->kind = Node::kString;
    return read_string(p, &out->text);
  }
  if (p[0] == '#' && p[1] == '"') {
    ++p;
    out->kind = Node::kRegex;
    return read_string(p, &out->text);
  }
  if (*p == ')') return false;
  out->kind = Node::kSymbol;
  while (*p && !strchr(" \t\r\n()\";", *p)) out->text.push_back(*p++);
  return !out->text.empty();
}

inline uint8_t op_bits(const std::string& op) {
  if (op == "default") return kDefault;
  if (op == "file*") return kRead | kWrite;
  if (op == "file-read*" || op == "file-read-data") return kRead;
  if (op == "file-write*" || op == "file-write-data" || op == "file-write-create") return kWrite;
  return 0;
}

// Adds the path filters of `n` to `out`; false for one this does not evaluate, (param ...) included.
inline bool add_filters(const Node& n, std::vector<Filter>* out) {
  if (n.kind != Node::kList || n.items.empty() || n.items[0].kind != Node::kSymbol) return false;
  const std::string& head = n.items[0].text;
  if (head == "require-any") {
    for (size_t i = 1; i < n.items.size(); ++i)
      if (!add_filters(n.items[i], out)) return false;
    return true;
  }
  if (n.items.size() != 2) return false;
  const Node& arg = n.items[1];
  Filter f{};
  if (head == "regex" && arg.kind == Node::kRegex) {
    f.kind = Filter::kRegex;
    f.re.reset(new regex_t, [](regex_t* r) {
      regfree(r);
      delete r;
    });
    if (regcomp(f.re.get(), arg.text.c_str(), REG_EXTENDED | REG_NOSUB)) {
      f.re.reset();  // never compiled: nothing to free
      return false;
    }
  } else if (arg.kind != Node::kString || arg.text.empty() || arg.text[0] != '/') {
    return false;
  } else if (head == "literal") {
    f.kind = Filter::kLiteral;
  } else if (head == "subpath") {
    f.kind = Filter::kSubpath;
  } else if (head == "prefix") {
    f.kind = Filter::kPrefix;
  } else {
    return false;
  }
  f.arg = arg.text;
  if (f.kind == Filter::kSubpath)
    while (f.arg.size() > 1 && f.arg.back() == '/') f.arg.pop_back();
  out->push_back(std::move(f));
  return true;
}

inline bool matches(const Filter& f, const char* path) {
  switch (f.kind) {
    case Filter::kLiteral:
      return f.arg == path;
    case Filter::kPrefix:
      return !strncmp(path, f.arg.c_str(), f.arg.size());
    case Filter::kSubpath:
      return f.arg == "/" || (!strncmp(path, f.arg.c_str(), f.arg.size()) &&
                              (path[f.arg.size()] == '\0' || path[f.arg.size()] == '/'));
    case Filter::kRegex:
      return f.re && regexec(f.re.get(), path, 0, nullptr, 0) == 0;
  }
  return false;
}

}  // namespace detail

// Reads the profile's allow/deny rules for files. A rule whose filters are not all path filters
// this evaluates (vnode-type, param, ...) is left out. False when the text is not SBPL.
inline bool parse(const char* text, Profile* out) {
  const char* p = text;
  for (;;) {
    detail::skip_space(p);
    if (!*p) return true;
    detail::Node n;
    if (!detail::read_node(p, &n, 0) || n.kind != detail::Node::kList) return false;
    if (n.items.empty() || n.items[0].kind != detail::Node::kSymbol) continue;
    const std::string& verb = n.items[0].text;
    if (verb != "allow" && verb != "deny") continue;
    Rule r;
    r.allow = verb == "allow";
    bool usable = true;
    for (size_t i = 1; i < n.items.size(); ++i) {
      const detail::Node& it = n.items[i];
      if (it.kind == detail::Node::kSymbol) {
        r.ops |= detail::op_bits(it.text);
      } else if (it.kind == detail::Node::kList && !it.items.empty() &&
                 it.items[0].kind == detail::Node::kSymbol && it.items[0].text == "with") {
        // (with report), (with no-sandbox), ...: how the rule acts, not what it matches.
      } else if (!detail::add_filters(it, &r.filters)) {
        usable = false;
      }
    }
    if (usable && r.ops) out->push_back(std::move(r));
  }
}

// Whether the profile lets the process do `op` (kRead or kWrite) on the canonical guest path.
inline bool allows(const Profile& prof, Op op, const char* path) {
  int filtered = -1, blanket = -1, fallback = -1;
  for (const Rule& r : prof) {
    const int v = r.allow ? 1 : 0;
    if (r.ops & op) {
      if (r.filters.empty()) {
        blanket = v;
      } else {
        for (const Filter& f : r.filters)
          if (detail::matches(f, path)) {
            filtered = v;
            break;
          }
      }
    }
    if ((r.ops & kDefault) && r.filters.empty()) fallback = v;
  }
  if (filtered >= 0) return filtered;
  if (blanket >= 0) return blanket;
  return fallback > 0;
}

}  // namespace idroid::sandbox::sbpl
