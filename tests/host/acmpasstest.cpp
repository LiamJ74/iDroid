// SPDX-License-Identifier: GPL-3.0-or-later

// Host test of the credential side of the credential manager (kernel/acm.cpp) and the primitives under it
// (kernel/crypto.cpp): hash vectors, PBKDF2 against a known answer, a passphrase sealed
// the way the client seals one, and a user record's ShadowHashData.
//   scripts/test-host.sh
#include <cstdio>
#include <cstring>
#include <string>

#include "../../kernel/acm.h"
#include "../../kernel/crypto.h"

using namespace idroid;

static int failures;

static void check(bool ok, const char* what) {
  if (!ok) {
    fprintf(stderr, "FAIL %s\n", what);
    ++failures;
  } else {
    printf("ok %s\n", what);
  }
}

static bool hex_is(const uint8_t* b, size_t n, const char* hex) {
  char s[3];
  for (size_t i = 0; i < n; ++i) {
    snprintf(s, sizeof s, "%02x", b[i]);
    if (memcmp(s, hex + 2 * i, 2)) return false;
  }
  return strlen(hex) == 2 * n;
}

static void unhex(const char* hex, uint8_t* out) {
  for (size_t i = 0; hex[2 * i]; ++i) sscanf(hex + 2 * i, "%2hhx", &out[i]);
}

// A record with ShadowHashData for "darwin": salt 00..1f, 1000 iterations (made with
// Python's hashlib and plistlib).
static const char kRecord[] =
    "\x62\x70\x6c\x69\x73\x74\x30\x30\xd2\x01\x02\x03\x05\x5e\x53\x68\x61\x64\x6f\x77\x48\x61\x73\x68\x44\x61\x74\x61\x54\x6e\x61\x6d"
    "\x65\xa1\x04\x4f\x11\x01\x13\x62\x70\x6c\x69\x73\x74\x30\x30\xd1\x01\x02\x5f\x10\x14\x53\x41\x4c\x54\x45\x44\x2d\x53\x48\x41\x35"
    "\x31\x32\x2d\x50\x42\x4b\x44\x46\x32\xd3\x03\x04\x05\x06\x07\x08\x57\x65\x6e\x74\x72\x6f\x70\x79\x5a\x69\x74\x65\x72\x61\x74\x69"
    "\x6f\x6e\x73\x54\x73\x61\x6c\x74\x4f\x10\x80\x35\x9e\xdf\x8e\x68\x94\xa2\x34\x07\xc6\x33\x28\xca\x45\xa3\x97\x50\x57\xbf\x7b\x24"
    "\x89\xea\xad\x20\xdf\x53\x23\x5a\x94\xd5\x15\xf1\xed\xbc\x24\x78\x09\xb5\xd1\x38\xb3\xbf\x46\x58\x77\x60\x44\xb6\x43\x47\x49\xa2"
    "\x3d\xbb\xb8\xc9\x4f\x27\xb8\x7a\x00\xc3\x07\xa7\x63\xe1\x44\x7e\x54\xf9\xfe\xff\x76\x1f\x68\x39\x14\x40\x41\x6d\xe9\x60\x08\x1d"
    "\x3d\x41\x7b\x7c\xf5\x88\x19\x8d\x22\x2a\xaa\x2e\x31\xb0\xf3\xcd\x66\x17\xb8\x3a\xd5\x0c\xab\x14\x41\xa2\x2c\x84\x1b\xef\xbb\xa8"
    "\xb5\xc1\x98\x12\xcb\x71\xd2\x71\xf6\x23\x5f\x11\x03\xe8\x4f\x10\x20\x00\x01\x02\x03\x04\x05\x06\x07\x08\x09\x0a\x0b\x0c\x0d\x0e"
    "\x0f\x10\x11\x12\x13\x14\x15\x16\x17\x18\x19\x1a\x1b\x1c\x1d\x1e\x1f\x08\x0b\x22\x29\x31\x3c\x41\xc4\xc7\x00\x00\x00\x00\x00\x00"
    "\x01\x01\x00\x00\x00\x00\x00\x00\x00\x09\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xea\xa1\x06\x56\x64\x61\x72"
    "\x77\x69\x6e\x00\x08\x00\x0d\x00\x1c\x00\x21\x00\x23\x01\x3a\x01\x3c\x00\x00\x00\x00\x00\x00\x02\x01\x00\x00\x00\x00\x00\x00\x00"
    "\x07\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x43"
    ;

int main() {
  uint8_t h[64];
  crypto::sha256(reinterpret_cast<const uint8_t*>("abc"), 3, h);
  check(hex_is(h, 32, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"), "sha256 abc");
  crypto::sha512(reinterpret_cast<const uint8_t*>("abc"), 3, h);
  check(hex_is(h, 64, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
                      "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"), "sha512 abc");
  crypto::pbkdf2_sha512(reinterpret_cast<const uint8_t*>("password"), 8,
                        reinterpret_cast<const uint8_t*>("salt"), 4, 1, h, 64);
  check(hex_is(h, 64, "867f70cf1ade02cff3752599a3a53dc4af34c7a669815ae5d513554e1c8cf252"
                      "c02d470a285a0501bad999bfe943c08f050235d7d68b1da55e63f73b60a57fce"), "pbkdf2-sha512");

  // Seen on a phone: the password sheet's "darwin" under a seed the kernel gave out.
  uint8_t seed[32], token[16], blob[39];
  unhex("4a0f06a22d9a2a3849ab7a6aefa3f346c974f764ac5d33c2aa2ae30c911a295b", seed);
  unhex("35d692dc4d460e98848f9ee9a2209b5b", token);
  unhex("021f5c11d0ed259c9c4748caebfb9490c853c7a74d0470abd1c2ff5b00bd3184f710dd5543e675", blob);
  std::string pw;
  check(acm::open_passphrase(seed, token, blob, sizeof blob, &pw) && pw == "darwin", "passphrase opens");
  blob[20] ^= 1;
  check(!acm::open_passphrase(seed, token, blob, sizeof blob, &pw) && pw.empty(), "altered passphrase refused");
  blob[20] ^= 1;
  token[0] ^= 1;
  check(!acm::open_passphrase(seed, token, blob, sizeof blob, &pw), "other context's token refused");

  const auto* rec = reinterpret_cast<const uint8_t*>(kRecord);
  const size_t rec_len = sizeof kRecord - 1;
  check(acm::user_password_matches(rec, rec_len, "darwin"), "record matches its password");
  check(!acm::user_password_matches(rec, rec_len, "darwim"), "record refuses another");
  check(!acm::user_password_matches(rec, rec_len, ""), "record refuses an empty one");
  check(!acm::user_password_matches(rec, rec_len - 8, "darwin"), "truncated record refused");

  printf("%s\n", failures ? "FAILED" : "all ok");
  return failures != 0;
}
