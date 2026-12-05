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

#include "rewriter/typing_log_key_chooser.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_key_store.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif  // __APPLE__
#if defined(__APPLE__) && TARGET_OS_OSX
#include "rewriter/typing_log_keychain.h"
#endif  // __APPLE__ && TARGET_OS_OSX

namespace mozc {
namespace typing_log {
namespace {

struct FactoryHolder {
  absl::Mutex mutex;
  std::function<std::unique_ptr<KeyStore>()> factory ABSL_GUARDED_BY(mutex);
};

FactoryHolder& Holder() {
  static absl::NoDestructor<FactoryHolder> holder;
  return *holder;
}

}  // namespace

std::unique_ptr<KeyStore> CreateDefaultKeyStore() {
  {
    FactoryHolder& holder = Holder();
    absl::MutexLock lock(holder.mutex);
    if (holder.factory) {
      return holder.factory();
    }
  }
#if defined(__APPLE__) && TARGET_OS_OSX
  return std::make_unique<KeychainKeyStore>(KeychainKeyStore::Options{});
#else   // __APPLE__ && TARGET_OS_OSX
  return nullptr;
#endif  // __APPLE__ && TARGET_OS_OSX
}

void SetDefaultKeyStoreFactoryForTesting(
    std::function<std::unique_ptr<KeyStore>()> factory) {
  FactoryHolder& holder = Holder();
  absl::MutexLock lock(holder.mutex);
  holder.factory = std::move(factory);
}

KeyChooser::KeyChooser(std::unique_ptr<KeyStore> store)
    : store_(std::move(store)) {}

KeyChooser::~KeyChooser() { Forget(); }

void KeyChooser::Forget() {
  if (key_.has_value()) {
    Wipe(&key_->key);
    key_.reset();
  }
}

void KeyChooser::Reset() {
  Forget();
  checked_at_ = absl::InfinitePast();
  next_try_ = absl::InfinitePast();
}

const KeyChooser::Key* KeyChooser::Get(absl::Time now) {
  if (store_ == nullptr || !IsAvailable()) {
    return nullptr;
  }
  if (key_.has_value()) {
    if (now - checked_at_ < kRecheckInterval) {
      return &*key_;
    }
    // Deleted from the keychain: lines written with it could not be read, so
    // stop using it. Any other answer (locked, error) keeps it.
    if (store_->Contains(key_->id) == KeyStore::Result::kNotFound) {
      Forget();
    } else {
      checked_at_ = now;
      return &*key_;
    }
  }
  if (now < next_try_) {
    return nullptr;
  }
  const Key* key = Load();
  if (key == nullptr) {
    next_try_ = now + kRetryInterval;
    return nullptr;
  }
  checked_at_ = now;
  return key;
}

const KeyChooser::Key* KeyChooser::Load() {
  // A locked keychain answers every read as if access was denied. Never make
  // a new key then.
  if (!store_->IsUnlocked()) {
    return nullptr;
  }
  std::vector<std::string> ids;
  const KeyStore::Result listed = store_->ListKeyIds(&ids);
  if (listed != KeyStore::Result::kOk &&
      listed != KeyStore::Result::kNotFound) {
    return nullptr;
  }
  for (const std::string& id : ids) {
    std::string key;
    switch (store_->Read(id, &key)) {
      case KeyStore::Result::kOk:
        if (KeyId(key) == id) {
          key_ = Key{std::move(key), id};
          return &*key_;
        }
        Wipe(&key);
        return nullptr;  // Not what its name says: leave everything alone.
      case KeyStore::Result::kNotFound:
      case KeyStore::Result::kDenied:
        Wipe(&key);
        continue;
      case KeyStore::Result::kLocked:
      case KeyStore::Result::kError:
        Wipe(&key);
        return nullptr;
    }
  }
  // None stored, or none this program may read without asking.
  std::string key;
  if (!store_->NewKey(&key) || key.size() != kKeySize) {
    Wipe(&key);
    return nullptr;
  }
  std::string id = KeyId(key);
  if (store_->Add(id, key) != KeyStore::Result::kOk) {
    Wipe(&key);
    return nullptr;
  }
  key_ = Key{std::move(key), std::move(id)};
  return &*key_;
}

}  // namespace typing_log
}  // namespace mozc
