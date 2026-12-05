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

#include "rewriter/typing_log_keychain.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/string_view.h"
#include "rewriter/typing_log_crypto.h"

// SecKeychain* and kSecUseAuthenticationUI are deprecated, but they are the
// only way to turn off the keychain's windows and to name a keychain file for
// the file-based login keychain, which an ad-hoc signed program has to use.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace mozc {
namespace typing_log {
namespace {

constexpr absl::string_view kLabel = "Oshiruko typing log key";
constexpr absl::string_view kKind = "encryption key";
constexpr absl::string_view kComment =
    "Encrypts the Oshiruko typing log. Deleting it makes the log lines "
    "written with it unreadable.";

template <typename T>
class ScopedCf {
 public:
  explicit ScopedCf(T ref = nullptr) : ref_(ref) {}
  ScopedCf(const ScopedCf&) = delete;
  ScopedCf& operator=(const ScopedCf&) = delete;
  ScopedCf(ScopedCf&& other) : ref_(other.ref_) { other.ref_ = nullptr; }
  ~ScopedCf() {
    if (ref_ != nullptr) {
      CFRelease(ref_);
    }
  }
  T get() const { return ref_; }
  T* out() { return &ref_; }

 private:
  T ref_;
};

ScopedCf<CFStringRef> MakeString(absl::string_view s) {
  return ScopedCf<CFStringRef>(CFStringCreateWithBytes(
      kCFAllocatorDefault, reinterpret_cast<const UInt8*>(s.data()), s.size(),
      kCFStringEncodingUTF8, false));
}

std::string ToStdString(CFStringRef s) {
  if (s == nullptr || CFGetTypeID(s) != CFStringGetTypeID()) {
    return "";
  }
  char buf[64];
  if (!CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8)) {
    return "";
  }
  return buf;
}

KeyStore::Result FromStatus(OSStatus status) {
  switch (status) {
    case errSecSuccess:
      return KeyStore::Result::kOk;
    case errSecItemNotFound:
      return KeyStore::Result::kNotFound;
    // What a read returns when the item's access list does not name this
    // program and no window may be shown: errSecAuthFailed for the file-based
    // keychain, the others for completeness.
    case errSecAuthFailed:
    case errSecInteractionNotAllowed:
    case errSecInteractionRequired:
    case errSecUserCanceled:
      return KeyStore::Result::kDenied;
    default:
      return KeyStore::Result::kError;
  }
}

bool IsKeyId(absl::string_view s) {
  return s.size() == kKeyIdSize &&
         std::all_of(s.begin(), s.end(), [](char c) {
           return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
         });
}

}  // namespace

KeychainKeyStore::KeychainKeyStore(Options options)
    : options_(std::move(options)) {
  if (!options_.keychain_path.empty()) {
    SecKeychainRef keychain = nullptr;
    if (SecKeychainOpen(options_.keychain_path.c_str(), &keychain) ==
        errSecSuccess) {
      keychain_ = keychain;
    }
  }
}

KeychainKeyStore::~KeychainKeyStore() {
  if (keychain_ != nullptr) {
    CFRelease(keychain_);
  }
}

bool KeychainKeyStore::Usable() const {
  if (!options_.keychain_path.empty()) {
    return keychain_ != nullptr;
  }
  // Inside a Bazel test only a named keychain file is used, so that no test
  // ever reads or adds an item in the login keychain of whoever runs it.
  return std::getenv("TEST_TMPDIR") == nullptr;
}

void KeychainKeyStore::PrepareCall() const {
  if (!options_.allow_ui) {
    // For the whole process. The converter shows no keychain window anywhere,
    // so a read that would need the user's OK fails at once instead.
    SecKeychainSetUserInteractionAllowed(false);
  }
}

bool KeychainKeyStore::IsUnlocked() {
  if (!Usable()) {
    return false;
  }
  PrepareCall();
  SecKeychainRef keychain = (SecKeychainRef)keychain_;
  ScopedCf<SecKeychainRef> default_keychain;
  if (keychain == nullptr) {
    if (SecKeychainCopyDefault(default_keychain.out()) != errSecSuccess) {
      return false;
    }
    keychain = default_keychain.get();
  }
  SecKeychainStatus status = 0;
  return SecKeychainGetStatus(keychain, &status) == errSecSuccess &&
         (status & kSecUnlockStateStatus) != 0;
}

namespace {

// A query for this store's items, with the keychain and window settings.
ScopedCf<CFMutableDictionaryRef> BaseQuery(absl::string_view service,
                                           const void* keychain,
                                           bool allow_ui, bool for_add) {
  ScopedCf<CFMutableDictionaryRef> query(CFDictionaryCreateMutable(
      kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
      &kCFTypeDictionaryValueCallBacks));
  CFDictionarySetValue(query.get(), kSecClass, kSecClassGenericPassword);
  const ScopedCf<CFStringRef> service_ref = MakeString(service);
  CFDictionarySetValue(query.get(), kSecAttrService, service_ref.get());
  if (keychain != nullptr) {
    if (for_add) {
      CFDictionarySetValue(query.get(), kSecUseKeychain, keychain);
    } else {
      const ScopedCf<CFArrayRef> list(
          CFArrayCreate(kCFAllocatorDefault, &keychain, 1,
                        &kCFTypeArrayCallBacks));
      CFDictionarySetValue(query.get(), kSecMatchSearchList, list.get());
    }
  }
  if (!allow_ui) {
    CFDictionarySetValue(query.get(), kSecUseAuthenticationUI,
                         kSecUseAuthenticationUIFail);
  }
  return query;
}

}  // namespace

KeyStore::Result KeychainKeyStore::ListKeyIds(std::vector<std::string>* ids) {
  ids->clear();
  if (!Usable()) {
    return Result::kError;
  }
  PrepareCall();
  ScopedCf<CFMutableDictionaryRef> query =
      BaseQuery(options_.service, keychain_, options_.allow_ui, false);
  CFDictionarySetValue(query.get(), kSecMatchLimit, kSecMatchLimitAll);
  CFDictionarySetValue(query.get(), kSecReturnAttributes, kCFBooleanTrue);
  ScopedCf<CFTypeRef> found;
  const OSStatus status = SecItemCopyMatching(query.get(), found.out());
  if (status != errSecSuccess) {
    return FromStatus(status);
  }
  if (found.get() == nullptr || CFGetTypeID(found.get()) != CFArrayGetTypeID()) {
    return Result::kError;
  }
  std::vector<std::pair<CFAbsoluteTime, std::string>> items;
  CFArrayRef array = (CFArrayRef)found.get();
  for (CFIndex i = 0; i < CFArrayGetCount(array); ++i) {
    CFDictionaryRef attrs = (CFDictionaryRef)CFArrayGetValueAtIndex(array, i);
    if (attrs == nullptr || CFGetTypeID(attrs) != CFDictionaryGetTypeID()) {
      continue;
    }
    const std::string id = ToStdString(
        (CFStringRef)CFDictionaryGetValue(attrs, kSecAttrAccount));
    if (!IsKeyId(id)) {
      continue;
    }
    CFAbsoluteTime created = 0;
    CFDateRef date = (CFDateRef)CFDictionaryGetValue(attrs, kSecAttrCreationDate);
    if (date != nullptr && CFGetTypeID(date) == CFDateGetTypeID()) {
      created = CFDateGetAbsoluteTime(date);
    }
    items.emplace_back(created, id);
  }
  std::stable_sort(items.begin(), items.end(),
                   [](const auto& a, const auto& b) { return a.first > b.first; });
  for (auto& item : items) {
    ids->push_back(std::move(item.second));
  }
  return Result::kOk;
}

KeyStore::Result KeychainKeyStore::Contains(absl::string_view key_id) {
  if (!Usable()) {
    return Result::kError;
  }
  PrepareCall();
  ScopedCf<CFMutableDictionaryRef> query =
      BaseQuery(options_.service, keychain_, options_.allow_ui, false);
  const ScopedCf<CFStringRef> account = MakeString(key_id);
  CFDictionarySetValue(query.get(), kSecAttrAccount, account.get());
  CFDictionarySetValue(query.get(), kSecReturnAttributes, kCFBooleanTrue);
  ScopedCf<CFTypeRef> found;
  return FromStatus(SecItemCopyMatching(query.get(), found.out()));
}

KeyStore::Result KeychainKeyStore::Read(absl::string_view key_id,
                                        std::string* key) {
  key->clear();
  if (!Usable()) {
    return Result::kError;
  }
  PrepareCall();
  ScopedCf<CFMutableDictionaryRef> query =
      BaseQuery(options_.service, keychain_, options_.allow_ui, false);
  const ScopedCf<CFStringRef> account = MakeString(key_id);
  CFDictionarySetValue(query.get(), kSecAttrAccount, account.get());
  CFDictionarySetValue(query.get(), kSecReturnData, kCFBooleanTrue);
  ScopedCf<CFTypeRef> found;
  const OSStatus status = SecItemCopyMatching(query.get(), found.out());
  if (status != errSecSuccess) {
    return FromStatus(status);
  }
  if (found.get() == nullptr || CFGetTypeID(found.get()) != CFDataGetTypeID()) {
    return Result::kError;
  }
  // The buffer of `found` belongs to the Security framework and is released
  // without being wiped; the caller wipes its own copy.
  CFDataRef data = (CFDataRef)found.get();
  key->assign(reinterpret_cast<const char*>(CFDataGetBytePtr(data)),
              CFDataGetLength(data));
  return Result::kOk;
}

KeyStore::Result KeychainKeyStore::Add(absl::string_view key_id,
                                       absl::string_view key) {
  if (!Usable() || !IsKeyId(key_id) || key.size() != kKeySize) {
    return Result::kError;
  }
  PrepareCall();
  ScopedCf<CFMutableDictionaryRef> query =
      BaseQuery(options_.service, keychain_, options_.allow_ui, true);
  const ScopedCf<CFStringRef> account = MakeString(key_id);
  const ScopedCf<CFStringRef> label = MakeString(kLabel);
  const ScopedCf<CFStringRef> kind = MakeString(kKind);
  const ScopedCf<CFStringRef> comment = MakeString(kComment);
  // No copy of the key: the CFData points at the caller's bytes.
  const ScopedCf<CFDataRef> data(CFDataCreateWithBytesNoCopy(
      kCFAllocatorDefault, reinterpret_cast<const UInt8*>(key.data()),
      key.size(), kCFAllocatorNull));
  CFDictionarySetValue(query.get(), kSecAttrAccount, account.get());
  CFDictionarySetValue(query.get(), kSecAttrLabel, label.get());
  CFDictionarySetValue(query.get(), kSecAttrDescription, kind.get());
  CFDictionarySetValue(query.get(), kSecAttrComment, comment.get());
  CFDictionarySetValue(query.get(), kSecAttrAccessible,
                       kSecAttrAccessibleWhenUnlockedThisDeviceOnly);
  CFDictionarySetValue(query.get(), kSecValueData, data.get());
  return FromStatus(SecItemAdd(query.get(), nullptr));
}

bool KeychainKeyStore::NewKey(std::string* key) {
  key->assign(kKeySize, '\0');
  if (SecRandomCopyBytes(kSecRandomDefault, kKeySize, key->data()) !=
      errSecSuccess) {
    Wipe(key);
    return false;
  }
  return true;
}

}  // namespace typing_log
}  // namespace mozc

#pragma clang diagnostic pop
