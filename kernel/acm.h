// SPDX-License-Identifier: GPL-3.0-or-later

// What the Apple Credential Manager stand-in answers to the commands that take reading a
// request, apart from the rest of the IOKit emulation so that it can be tested alone
// (tests/host/acmtest.cpp).
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace idroid::acm {

// The size of the answer to the ratchet's "configuration and status": LocalAuthentication
// takes exactly this many bytes, and reads the status from offset 0x100 of them.
constexpr uint32_t kRatchetStateSize = 0x200;

// The answer to "verify policy" (command 0x03) for a device owner's policy on a device
// with no passcode: not satisfied (the word the library reads as the verdict), then the one
// requirement that would satisfy it, a validated passcode, as the library deserializes it:
// type 1, state 1 (not met), 1 (the two words its own new requirements start with), then 4
// bytes of data, 0. coreauthd (ModuleACM) turns that requirement into its passcode
// mechanism, which finds no passcode set and answers LAErrorPasscodeNotSet (-5): what
// Photos takes to mean there is nothing to ask for. Nothing is ever answered as satisfied.
constexpr uint32_t kUnsatisfiedPasscode[] = {0, 1, 1, 1, 4, 0};

// The request: the command header (8 bytes), the context (16), the policy's name and its
// NUL, then flags and parameters. True where the request holds a name and it is one of the
// device owner's policies (DeviceOwnerAuthentication, ...WithBiometrics, ...WithWatch);
// other policies are not answered here.
inline bool device_owner_policy(const void* request, size_t size) {
  constexpr size_t kName = 8 + 16;
  constexpr char kPrefix[] = "DeviceOwnerAuthentication";
  if (size <= kName) return false;
  const auto* name = static_cast<const char*>(request) + kName;
  return memchr(name, 0, size - kName) && !strncmp(name, kPrefix, sizeof kPrefix - 1);
}

// GetEnvironmentVariable (command 0x19): header (8 bytes) followed by the variable's u32
// id. On macOS, SecurityAgent queries variables 16 and 20 at login for preboot/SmartCard
// token credentials; answering them with 4 zero bytes makes SecurityAgent treat "" as a
// paired SmartCard user and poll ctkd for 120 seconds before showing the login window.
// Answering them as absent (kIOReturnNotFound) lets login proceed immediately, while other
// variables keep their 4-byte zero reply.
inline bool absent_env_variable(const void* request, size_t size) {
  if (size < 8 + 4) return false;
  uint32_t id = 0;
  memcpy(&id, static_cast<const uint8_t*>(request) + 8, 4);
  return id == 16 || id == 20;
}

// SEPControl's request: the command header (8 bytes: 'DRCS', 0x33, version), the context
// (16), a parameter count (u32) and that many parameters (type u32, length u32, data), then
// the input's length (u32) and the input. Sets `length` to the number of bytes the answer
// carries after its own length word; false where the request does not hold together.
//
// The one input known here is {1, 2, 0} (three u32): the Stolen Device Protection ratchet's
// configuration and status. All zero is a ratchet that was never started, which is that of
// a device with no passcode. Everything else (such as {1, 1, 0}, the ratchet's reset) is
// answered empty.
inline bool sep_control(const void* request, size_t size, uint32_t& length) {
  const auto* in = static_cast<const uint8_t*>(request);
  size_t at = 8 + 16;
  auto word = [&](uint32_t& v) {
    if (size < 4 || at > size - 4) return false;
    memcpy(&v, in + at, 4);
    at += 4;
    return true;
  };
  uint32_t parameters = 0, input = 0;
  if (!word(parameters)) return false;
  for (uint32_t i = 0; i < parameters; ++i) {
    uint32_t type = 0, bytes = 0;
    if (!word(type) || !word(bytes) || bytes > size - at) return false;
    at += bytes;
  }
  if (!word(input) || input > size - at) return false;
  length = 0;
  if (input == 12) {
    uint32_t code = 0, operation = 0;
    if (!word(code) || !word(operation)) return false;
    if (code == 1 && operation == 2) length = kRatchetStateSize;
  }
  return true;
}

// The credential side (kernel/acm.cpp): contexts that hold a passphrase coreauthd gives,
// checked against the local administrators, so Settings' padlock and other
// DeviceOwnerAuthentication prompts take an administrator's password.

// What request returns for a command it leaves to iokit.cpp's answers above.
constexpr size_t kUnhandled = ~size_t{0};

// One call of the user client's selector 0: 'DRCS', u8 command, 2 bytes, u8 2, then the
// command's payload. out (out_len bytes) takes the answer; returns its length, or kUnhandled.
size_t request(const uint8_t* in, size_t in_len, uint8_t* out, size_t out_len);

// A passphrase as the client sends it (u8 2, a 16-byte IV, the AES-256-GCM ciphertext,
// the 16-byte tag), under the key HKDF-SHA-256 makes from the context's seed (salt: its
// token; info: "acm_transport"). False when it is not one or does not open.
bool open_passphrase(const uint8_t seed[32], const uint8_t token[16], const uint8_t* blob,
                     size_t len, std::string* password);

// Whether password matches an OpenDirectory user record (a binary plist) by its
// SALTED-SHA512-PBKDF2 ShadowHashData.
bool user_password_matches(const uint8_t* plist, size_t len, const std::string& password);

}  // namespace idroid::acm
