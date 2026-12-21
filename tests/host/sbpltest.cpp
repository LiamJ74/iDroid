// SPDX-License-Identifier: GPL-3.0-or-later

// kernel/sbpl.h: the expected answers are sandbox-exec's on macOS 26 for the same profiles.
#include "../../kernel/sbpl.h"

#include <cstdio>

using namespace idroid::sandbox::sbpl;

static int g_fail = 0;

static void expect(const char* text, Op op, const char* path, bool want) {
  Profile p;
  if (!parse(text, &p)) {
    printf("FAIL parse: %s\n", text);
    ++g_fail;
    return;
  }
  if (allows(p, op, path) != want) {
    printf("FAIL %s %s: want %s in %s\n", op == kWrite ? "write" : "read", path, want ? "allow" : "deny", text);
    ++g_fail;
  }
}

int main() {
  // Precedence, measured with sandbox-exec.
  expect("(version 1)(allow file-write* (literal \"/d/a\"))(deny file-write*)(allow default)", kWrite, "/d/a", true);
  expect("(version 1)(deny file-write*)(allow file-write* (literal \"/d/a\"))(allow default)", kWrite, "/d/a", true);
  expect("(version 1)(allow default)(deny file-write* (literal \"/d/a\"))", kWrite, "/d/a", false);
  expect("(version 1)(deny file-write* (literal \"/d/a\"))(allow default)", kWrite, "/d/a", false);
  expect("(version 1)(deny file-write* (subpath \"/d\"))(allow file-write* (literal \"/d/a\"))(allow default)",
         kWrite, "/d/a", true);
  expect("(version 1)(allow file-write* (literal \"/d/a\"))(deny file-write* (subpath \"/d\"))(allow default)",
         kWrite, "/d/a", false);

  // Homebrew's profile, shortened.
  const char* brew =
      "(version 1)\n(debug deny) ; log all denied operations\n"
      "(deny file-read* (subpath \"/Users/u/Documents\"))\n"
      "(allow file-write* (subpath \"/opt/homebrew/var/tmp/unpack\"))\n"
      "(deny file-write* (literal \"/opt/homebrew/bin/brew\"))\n"
      "(allow file-write*\n    (literal \"/dev/null\")\n    (regex #\"^/dev/fd/[0-9]+$\")\n    )\n"
      "(deny file-write*) ; deny non-allowlist file write operations\n"
      "(allow process-exec (literal \"/bin/ps\") (with no-sandbox))\n"
      "(allow default) ; allow everything else\n";
  expect(brew, kWrite, "/opt/homebrew/bin/brew", false);
  expect(brew, kWrite, "/opt/homebrew/Library/x", false);
  expect(brew, kWrite, "/opt/homebrew/var/tmp/unpack/a/b", true);
  expect(brew, kWrite, "/opt/homebrew/var/tmp/unpack2", false);
  expect(brew, kWrite, "/dev/null", true);
  expect(brew, kWrite, "/dev/fd/12", true);
  expect(brew, kWrite, "/dev/fd/1x", false);
  expect(brew, kRead, "/opt/homebrew/bin/brew", true);
  expect(brew, kRead, "/Users/u/Documents/f", false);
  expect(brew, kRead, "/Users/u/Documentsx", true);

  // No default: denied. A rule with a filter this does not evaluate is left out.
  expect("(version 1)", kRead, "/a", false);
  expect("(version 1)(allow default)(deny file-write* (vnode-type REGULAR-FILE))", kWrite, "/a", true);

  Profile bad;
  if (parse("(version 1)(allow default", &bad)) {
    printf("FAIL unbalanced profile parsed\n");
    ++g_fail;
  }
  printf(g_fail ? "sbpltest: %d failed\n" : "sbpltest: ok\n", g_fail);
  return g_fail != 0;
}
