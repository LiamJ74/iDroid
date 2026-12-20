// SPDX-License-Identifier: GPL-3.0-or-later

// AppleCredentialManager's contexts (kernel/acm.h). What each command carries, as coreauthd
// sends it (after the 8-byte header; integers little-endian):
//   0x24 create a context: out 16 bytes, the token coreauthd names it by, and its number
//        (u32) at 17;
//   0x02 delete one: the token;
//   0x13 the token, around each evaluation and when the context is exported: not a
//        deletion, the context is used after it;
//   0x19 an environment variable: u32 its number; only 0x45, the disposable context pool;
//   0x29 a context's data: token, u32 type | property << 16, u8 1 to ask its size (out 4,
//        u32) or 0 for it, then parameters. Type 0x0d is the seed the client encrypts a
//        passphrase under, 7 the passphrase as it gave it (property 1: when it was set);
//   0x28 sets one: token, u32 type, u32 length, the data, then parameters. Type 7 with
//        nothing clears the passphrase;
//   0x03 whether a context satisfies a policy: token, the policy's name (NUL-terminated),
//        then its parameters; out u32 non-zero if it does, then the requirement, serialized.
// Contexts live in the process that makes them; only coreauthd does. What is not answered
// here (request returns kUnhandled) gets iokit.cpp's answer for a Mac with no passcode.
#include "acm.h"

#include <fcntl.h>
#include <stdlib.h>
#include <unistd.h>

#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include "crypto.h"
#include "log.h"
#include "path.h"

namespace idroid::acm {
namespace {

struct Context {
  uint8_t token[16];
  uint8_t seed[32];
  bool has_seed = false;
  bool owner = false;  // a passphrase of the device's owner was given
  std::vector<uint8_t> passphrase;  // as the client sent it, still encrypted
};

std::mutex g_mu;
std::vector<Context> g_contexts;
uint32_t g_next_id = 1;

Context* find(const uint8_t* token) {
  for (auto& c : g_contexts)
    if (!memcmp(c.token, token, 16)) return &c;
  return nullptr;
}

uint32_t le32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

// A binary property list (bplist00), read in place. Every offset is checked: the files
// are the guest's.
class Bplist {
 public:
  struct Obj {
    uint8_t kind = 0;  // the marker's high nibble: 1 integer, 4 data, 5 ASCII, A array, D dict
    uint64_t len = 0;  // element count, byte count, or an integer's value
    size_t at = 0;     // where its contents start
  };

  bool open(const uint8_t* d, size_t n) {
    if (n < 40 || memcmp(d, "bplist00", 8)) return false;
    d_ = d;
    n_ = n;
    const uint8_t* t = d + n - 32;
    off_size_ = t[6];
    ref_size_ = t[7];
    count_ = be(t + 8, 8);
    top_ = be(t + 16, 8);
    table_ = be(t + 24, 8);
    return off_size_ >= 1 && off_size_ <= 8 && ref_size_ >= 1 && ref_size_ <= 8 && table_ < n &&
           count_ <= (n - table_) / off_size_;
  }
  bool top(Obj* o) const { return object(top_, o); }

  bool object(uint64_t ref, Obj* o) const {
    if (ref >= count_) return false;
    const uint64_t off = be(d_ + table_ + ref * off_size_, off_size_);
    if (off < 8 || off >= table_) return false;
    const uint8_t m = d_[off];
    o->kind = m >> 4;
    o->at = off + 1;
    if (o->kind == 1) {
      const size_t size = size_t{1} << (m & 0xf);
      if (size > 8 || o->at + size > table_) return false;
      o->len = be(d_ + o->at, size);
      return true;
    }
    if (o->kind != 4 && o->kind != 5 && o->kind != 0xa && o->kind != 0xd) return false;
    o->len = m & 0xf;
    if (o->len == 0xf) {  // the count follows, as an integer object
      if (o->at >= table_ || d_[o->at] >> 4 != 1) return false;
      const size_t size = size_t{1} << (d_[o->at] & 0xf);
      if (size > 8 || o->at + 1 + size > table_) return false;
      o->len = be(d_ + o->at + 1, size);
      o->at += 1 + size;
    }
    const uint64_t unit = o->kind == 0xa ? ref_size_ : o->kind == 0xd ? 2 * ref_size_ : 1;
    return o->len <= (table_ - o->at) / unit;
  }

  // The i-th element of an array, or a dict's value for key.
  bool element(const Obj& array, uint64_t i, Obj* o) const {
    return array.kind == 0xa && i < array.len && object(be(d_ + array.at + i * ref_size_, ref_size_), o);
  }
  bool value(const Obj& dict, const char* key, Obj* o) const {
    if (dict.kind != 0xd) return false;
    const size_t klen = strlen(key);
    for (uint64_t i = 0; i < dict.len; ++i) {
      Obj k;
      if (object(be(d_ + dict.at + i * ref_size_, ref_size_), &k) && k.kind == 5 && k.len == klen &&
          !memcmp(d_ + k.at, key, klen))
        return object(be(d_ + dict.at + (dict.len + i) * ref_size_, ref_size_), o);
    }
    return false;
  }
  const uint8_t* bytes(const Obj& o) const { return d_ + o.at; }

 private:
  static uint64_t be(const uint8_t* p, size_t n) {
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v = (v << 8) | p[i];
    return v;
  }
  const uint8_t* d_ = nullptr;
  size_t n_ = 0;
  unsigned off_size_ = 0, ref_size_ = 0;
  uint64_t count_ = 0, top_ = 0, table_ = 0;
};

bool read_guest(const std::string& guest, std::vector<uint8_t>* out) {
  char host[path::kMax];
  if (path::resolve(guest.c_str(), true, host)) return false;
  const int fd = ::open(host, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  out->resize(1 << 20);
  size_t n = 0;
  ssize_t r;
  while (n < out->size() && (r = ::read(fd, out->data() + n, out->size() - n)) > 0) n += r;
  ::close(fd);
  out->resize(n);
  return n > 0;
}

// Whether password is that of one of the local administrators (the users the admin group
// lists). ponytail: any administrator's, not the session owner's: authd checks the session
// owner is one itself. Bind it to the user once the credential says whose it is.
bool admin_password(const std::string& password) {
  static const std::string kNode = "/private/var/db/dslocal/nodes/Default/";
  std::vector<uint8_t> group;
  Bplist g;
  Bplist::Obj top, users, name;
  if (!read_guest(kNode + "groups/admin.plist", &group) || !g.open(group.data(), group.size()) ||
      !g.top(&top) || !g.value(top, "users", &users))
    return false;
  for (uint64_t i = 0; g.element(users, i, &name); ++i) {
    if (name.kind != 5 || name.len == 0 || name.len > 255) continue;
    const std::string user(reinterpret_cast<const char*>(g.bytes(name)), name.len);
    if (user[0] == '.' || user.find('/') != std::string::npos) continue;
    std::vector<uint8_t> rec;
    if (read_guest(kNode + "users/" + user + ".plist", &rec) &&
        user_password_matches(rec.data(), rec.size(), password))
      return true;
  }
  return false;
}

}  // namespace

bool open_passphrase(const uint8_t seed[32], const uint8_t token[16], const uint8_t* blob,
                     size_t len, std::string* password) {
  if (len < 33 || blob[0] != 2) return false;
  static const char kInfo[] = "acm_transport";
  uint8_t key[32];
  crypto::hkdf_sha256(seed, 32, token, 16, reinterpret_cast<const uint8_t*>(kInfo), sizeof kInfo - 1,
                      key, 32);
  const size_t n = len - 33;
  password->assign(n, '\0');
  const bool ok = crypto::aes256_gcm_decrypt(key, blob + 1, 16, blob + 17, n, blob + 17 + n,
                                             reinterpret_cast<uint8_t*>(&(*password)[0]));
  memset(key, 0, sizeof key);
  if (!ok) password->clear();
  return ok;
}

bool user_password_matches(const uint8_t* plist, size_t len, const std::string& password) {
  Bplist rec;
  Bplist::Obj top, hashes, blob;
  if (!rec.open(plist, len) || !rec.top(&top) || !rec.value(top, "ShadowHashData", &hashes)) return false;
  for (uint64_t i = 0; rec.element(hashes, i, &blob); ++i) {
    Bplist shadow;
    Bplist::Obj stop, pbkdf, entropy, salt, iterations;
    if (blob.kind != 4 || !shadow.open(rec.bytes(blob), blob.len) || !shadow.top(&stop) ||
        !shadow.value(stop, "SALTED-SHA512-PBKDF2", &pbkdf) || !shadow.value(pbkdf, "entropy", &entropy) ||
        !shadow.value(pbkdf, "salt", &salt) || !shadow.value(pbkdf, "iterations", &iterations) ||
        entropy.kind != 4 || salt.kind != 4 || iterations.kind != 1 || entropy.len == 0 ||
        entropy.len > 256 || salt.len == 0 || iterations.len == 0 || iterations.len > 1000000)
      continue;
    uint8_t got[256];
    crypto::pbkdf2_sha512(reinterpret_cast<const uint8_t*>(password.data()), password.size(),
                          shadow.bytes(salt), salt.len, static_cast<uint32_t>(iterations.len), got,
                          entropy.len);
    const bool ok = crypto::equal(got, shadow.bytes(entropy), entropy.len);
    memset(got, 0, sizeof got);
    if (ok) return true;
  }
  return false;
}

size_t request(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len) {
  if (in_len < 8) return kUnhandled;
  const uint8_t cmd = in[4];
  const uint8_t* p = in + 8;
  const size_t n = in_len - 8;
  std::lock_guard<std::mutex> lock(g_mu);
  switch (cmd) {
    case 0x24:
    case 0x34:
      if (out_len < 21) return kUnhandled;
      {
        Context c;
        arc4random_buf(c.token, 16);
        g_contexts.push_back(c);
        const uint32_t id = g_next_id++;
        memset(out, 0, 21);
        memcpy(out, c.token, 16);
        memcpy(out + 17, &id, 4);
      }
      return 21;
    case 0x19:
      // Variable 0x45, the disposable context pool, in u16 words: size, then (word 6) how
      // many are used, (word 8) how many are taken. With a size of 0 coreauthd finds "no
      // free slots" and the password it was given never satisfies the policy.
      // ponytail: 32 contexts, none taken; count them if one runs out.
      if (n >= 4 && le32(p) == 0x45 && out_len >= 2) {
        memset(out, 0, out_len);
        out[0] = 32;
        return out_len;
      }
      return kUnhandled;
    case 0x02:
      if (n >= 16)
        if (Context* c = find(p)) {
          if (!c->passphrase.empty()) memset(c->passphrase.data(), 0, c->passphrase.size());
          std::swap(*c, g_contexts.back());
          g_contexts.pop_back();
        }
      return 0;
    case 0x29:
      if (n >= 21)
        if (Context* c = find(p)) {
          const uint32_t type = le32(p + 16);
          const bool size_only = p[20] != 0;
          if (type == 0x0d && !c->has_seed) {
            arc4random_buf(c->seed, 32);
            c->has_seed = true;
          }
          const uint8_t* data = nullptr;
          uint32_t len = 0;
          if (type == 0x0d) {
            data = c->seed, len = 32;
          } else if (type == 7 && !c->passphrase.empty()) {
            data = c->passphrase.data(), len = static_cast<uint32_t>(c->passphrase.size());
          } else {
            return kUnhandled;
          }
          // ponytail: no modification time (property 1 of type 7): 8 bytes of seconds
          // crash coreauthd, none only makes it warn. Answer it once its format is known.
          if (size_only) {
            if (out_len < 4) return kUnhandled;
            memcpy(out, &len, 4);
            return 4;
          }
          if (len > out_len) return kUnhandled;
          memcpy(out, data, len);
          return len;
        }
      return kUnhandled;
    case 0x28:
      if (n >= 24)
        if (Context* c = find(p)) {
          const uint32_t type = le32(p + 16);
          const uint32_t len = le32(p + 20);
          ILOG(kMissing, "ACM set data type %#x, %u bytes", type, len);
          std::string password;
          if (type == 7 && len == 0) {
            c->owner = false;
            c->passphrase.clear();
          } else if (type == 7 && c->has_seed && len <= n - 24 &&
                     open_passphrase(c->seed, c->token, p + 24, len, &password)) {
            c->owner = admin_password(password);
            logf("ikernel: ACM passphrase %s\n", c->owner ? "verified" : "rejected");
            if (!password.empty()) memset(&password[0], 0, password.size());
            // Kept only when it is an administrator's: coreauthd reads it back (opening it
            // with the seed it holds) for whoever asks authd for the password, as on a Mac.
            if (c->owner) {
              c->passphrase.assign(p + 24, p + 24 + len);
            } else {
              c->passphrase.clear();
            }
          }
        }
      return 0;
    case 0x03:
      if (n > 16)
        if (Context* c = find(p)) {
          const char* name = reinterpret_cast<const char*>(p + 16);
          const size_t max = n - 16;
          if (c->owner && strnlen(name, max) < max && !strcmp(name, "DeviceOwnerAuthentication") &&
              out_len >= 20) {
            // Satisfied, then the requirement it was checked against, which the client
            // always reads (16 bytes at least): u32 type, state, version, data size.
            // ponytail: a data-less leaf (type 6) in state 2; the real one is the policy's tree.
            static const uint32_t kReply[5] = {1, 6, 2, 1, 0};
            memcpy(out, kReply, sizeof kReply);
            return sizeof kReply;
          }
        }
      return kUnhandled;
  }
  return kUnhandled;
}

}  // namespace idroid::acm
