// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Where the typing log keys are kept: the login Keychain on macOS
// (typing_log_keychain.h), a fake in tests.

#ifndef MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_
#define MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_

#include <string>
#include <vector>

#include "absl/strings/string_view.h"

namespace mozc {
namespace typing_log {

// One key per item, named by its key id. Each call returns at once and, in the
// converter, never shows any window.
class KeyStore {
 public:
  enum class Result {
    kOk,
    kNotFound,  // No such item.
    kDenied,    // The item exists, but this program may not read it without
                // asking the user.
    kLocked,    // The keychain is locked. (The Keychain store reports a locked
                // keychain as kDenied; callers check IsUnlocked() first.)
    kError,     // Anything else.
  };

  virtual ~KeyStore() = default;

  // False if the keychain is locked or cannot be checked.
  virtual bool IsUnlocked() = 0;
  // Ids of every stored key, newest first. Reads names only, no keys.
  virtual Result ListKeyIds(std::vector<std::string>* ids) = 0;
  // Whether the item still exists. Reads its name only.
  virtual Result Contains(absl::string_view key_id) = 0;
  virtual Result Read(absl::string_view key_id, std::string* key) = 0;
  // Adds a new item; never replaces one.
  virtual Result Add(absl::string_view key_id, absl::string_view key) = 0;
  // A new random 256-bit key.
  virtual bool NewKey(std::string* key) = 0;
};

}  // namespace typing_log
}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_KEY_STORE_H_
