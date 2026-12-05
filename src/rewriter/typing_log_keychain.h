// Copyright 2010-2021, Google Inc.
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
// notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
// copyright notice, this list of conditions and the following disclaimer
// in the documentation and/or other materials provided with the
// distribution.
//     * Neither the name of Google Inc. nor the names of its
// contributors may be used to endorse or promote products derived from
// this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

// Typing log keys as generic passwords in the user's login Keychain (macOS).
//
// Service "Oshiruko typing log key", account = the key id, one item per key.
// Items are not synchronised (no kSecAttrSynchronizable), and are created
// with kSecAttrAccessibleWhenUnlockedThisDeviceOnly. An ad-hoc signed program
// can only use the file-based login keychain, which accepts that flag but
// does not keep it; that keychain is a file on this Mac, not part of iCloud
// Keychain, and its items can be read only while it is unlocked.
//
// macOS lets only the build of the program that made an item read it without
// asking. With `allow_ui` false a read by any other build (the converter
// after an update) fails at once with errSecAuthFailed, reported as kDenied,
// and so does every read while the keychain is locked.

#ifndef MOZC_REWRITER_TYPING_LOG_KEYCHAIN_H_
#define MOZC_REWRITER_TYPING_LOG_KEYCHAIN_H_

#include <string>
#include <vector>

#include "absl/strings/string_view.h"
#include "rewriter/typing_log_key_store.h"

namespace mozc {
namespace typing_log {

inline constexpr absl::string_view kKeychainService = "Oshiruko typing log key";

class KeychainKeyStore : public KeyStore {
 public:
  struct Options {
    // False (the converter): macOS must never show a window; an item that
    // would need the user's OK counts as kDenied. True (the reader tool):
    // macOS may ask the user to allow access.
    bool allow_ui = false;
    // "" = the default keychain (the login keychain). Otherwise this keychain
    // file only; it is opened, never added to the search list.
    std::string keychain_path;
    std::string service = std::string(kKeychainService);
  };

  explicit KeychainKeyStore(Options options);
  ~KeychainKeyStore() override;

  bool IsUnlocked() override;
  Result ListKeyIds(std::vector<std::string>* ids) override;
  Result Contains(absl::string_view key_id) override;
  Result Read(absl::string_view key_id, std::string* key) override;
  Result Add(absl::string_view key_id, absl::string_view key) override;
  // From SecRandomCopyBytes.
  bool NewKey(std::string* key) override;

 private:
  // False if this store must not touch the keychain (see the .mm file).
  bool Usable() const;
  void PrepareCall() const;

  const Options options_;
  // SecKeychainRef of `keychain_path`, or nullptr.
  const void* keychain_ = nullptr;
};

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_KEYCHAIN_H_
