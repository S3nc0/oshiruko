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

// The Keychain store against a real, temporary keychain file. HOME is set to
// the test's temporary folder before the Security framework is used, and
// each test checks that the keychain search list it sees is empty (so it is
// not the user's) before it creates anything. The keychain file is opened by
// path only, never added to a search list or made the default, and deleted
// at the end. Nothing here can reach the login keychain.

#include "rewriter/typing_log_keychain.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <sys/stat.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "base/file_util.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_key_store.h"
#include "rewriter/typing_log_reader.h"
#include "rewriter/typing_log_writer.h"
#include "testing/gmock.h"
#include "testing/gunit.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

namespace mozc {
namespace typing_log {
namespace {

// Runs before main(), so before any keychain call reads the preferences.
const bool kHomeIsTemporary = [] {
  const char* tmp = std::getenv("TEST_TMPDIR");
  if (tmp == nullptr) {
    return false;
  }
  setenv("HOME", tmp, 1);
  setenv("CFFIXED_USER_HOME", tmp, 1);
  return true;
}();

long SearchListSize() {
  CFArrayRef list = nullptr;
  if (SecKeychainCopyDomainSearchList(kSecPreferencesDomainUser, &list) !=
      errSecSuccess) {
    return -1;
  }
  const long size = list == nullptr ? 0 : CFArrayGetCount(list);
  if (list != nullptr) {
    CFRelease(list);
  }
  return size;
}

class KeychainKeyStoreTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (!kHomeIsTemporary || SearchListSize() != 0) {
      GTEST_SKIP() << "not run: the keychain search list is not the test's own";
    }
    path_ = absl::StrCat(
        std::getenv("TEST_TMPDIR"), "/",
        ::testing::UnitTest::GetInstance()->current_test_info()->name(),
        ".keychain-db");
    ASSERT_EQ(SecKeychainCreate(path_.c_str(), 4, "test", false, nullptr,
                                &keychain_),
              errSecSuccess);
    EXPECT_EQ(SearchListSize(), 0);
  }

  void TearDown() override {
    if (keychain_ != nullptr) {
      EXPECT_EQ(SecKeychainDelete(keychain_), errSecSuccess);
      CFRelease(keychain_);
      EXPECT_EQ(SearchListSize(), 0);
    }
  }

  std::unique_ptr<KeychainKeyStore> MakeStore() {
    KeychainKeyStore::Options options;
    options.keychain_path = path_;
    return std::make_unique<KeychainKeyStore>(options);
  }

  // The attributes of the item key_id.
  CFDictionaryRef CopyAttributes(const std::string& key_id) {
    const void* list_values[] = {keychain_};
    CFArrayRef list =
        CFArrayCreate(nullptr, list_values, 1, &kCFTypeArrayCallBacks);
    CFStringRef service = CFStringCreateWithCString(
        nullptr, std::string(kKeychainService).c_str(), kCFStringEncodingUTF8);
    CFStringRef account = CFStringCreateWithCString(nullptr, key_id.c_str(),
                                                    kCFStringEncodingUTF8);
    const void* keys[] = {kSecClass, kSecAttrService, kSecAttrAccount,
                          kSecMatchSearchList, kSecReturnAttributes};
    const void* values[] = {kSecClassGenericPassword, service, account, list,
                            kCFBooleanTrue};
    CFDictionaryRef query =
        CFDictionaryCreate(nullptr, keys, values, 5,
                           &kCFTypeDictionaryKeyCallBacks,
                           &kCFTypeDictionaryValueCallBacks);
    CFTypeRef result = nullptr;
    SecItemCopyMatching(query, &result);
    CFRelease(query);
    CFRelease(account);
    CFRelease(service);
    CFRelease(list);
    return (CFDictionaryRef)result;
  }

  std::string path_;
  SecKeychainRef keychain_ = nullptr;
};

TEST_F(KeychainKeyStoreTest, AddReadListContains) {
  auto store = MakeStore();
  EXPECT_TRUE(store->IsUnlocked());
  std::vector<std::string> ids;
  EXPECT_EQ(store->ListKeyIds(&ids), KeyStore::Result::kNotFound);
  EXPECT_TRUE(ids.empty());

  std::string key;
  ASSERT_TRUE(store->NewKey(&key));
  ASSERT_EQ(key.size(), kKeySize);
  const std::string id = KeyId(key);
  EXPECT_EQ(store->Add(id, key), KeyStore::Result::kOk);
  EXPECT_NE(store->Add(id, key), KeyStore::Result::kOk);  // Never replaced.

  EXPECT_EQ(store->ListKeyIds(&ids), KeyStore::Result::kOk);
  EXPECT_EQ(ids, std::vector<std::string>{id});
  EXPECT_EQ(store->Contains(id), KeyStore::Result::kOk);
  EXPECT_EQ(store->Contains("0123456789abcdef"), KeyStore::Result::kNotFound);
  std::string read;
  EXPECT_EQ(store->Read(id, &read), KeyStore::Result::kOk);
  EXPECT_EQ(read, key);
  EXPECT_EQ(store->Read("0123456789abcdef", &read),
            KeyStore::Result::kNotFound);
}

TEST_F(KeychainKeyStoreTest, ItemAttributes) {
  auto store = MakeStore();
  std::string key;
  ASSERT_TRUE(store->NewKey(&key));
  const std::string id = KeyId(key);
  ASSERT_EQ(store->Add(id, key), KeyStore::Result::kOk);
  CFDictionaryRef attrs = CopyAttributes(id);
  ASSERT_NE(attrs, nullptr);
  // Not synchronised.
  CFTypeRef sync = CFDictionaryGetValue(attrs, kSecAttrSynchronizable);
  EXPECT_TRUE(sync == nullptr || sync == kCFBooleanFalse);
  CFStringRef label = (CFStringRef)CFDictionaryGetValue(attrs, kSecAttrLabel);
  ASSERT_NE(label, nullptr);
  char buf[128];
  ASSERT_TRUE(CFStringGetCString(label, buf, sizeof(buf), kCFStringEncodingUTF8));
  EXPECT_STREQ(buf, "Oshiruko typing log key");
  CFRelease(attrs);
}

TEST_F(KeychainKeyStoreTest, ChooserMakesOneKeyAndFindsItAgain) {
  KeyChooser first(MakeStore());
  const absl::Time now = absl::FromUnixSeconds(1800000000);
  const KeyChooser::Key* key = first.Get(now);
  ASSERT_NE(key, nullptr);
  KeyChooser second(MakeStore());
  const KeyChooser::Key* again = second.Get(now);
  ASSERT_NE(again, nullptr);
  EXPECT_EQ(again->id, key->id);
  EXPECT_EQ(again->key, key->key);
  std::vector<std::string> ids;
  MakeStore()->ListKeyIds(&ids);
  EXPECT_EQ(ids.size(), 1);
}

// A locked keychain: no key, no new item, and no window.
TEST_F(KeychainKeyStoreTest, Locked) {
  auto store = MakeStore();
  std::string key;
  ASSERT_TRUE(store->NewKey(&key));
  const std::string id = KeyId(key);
  ASSERT_EQ(store->Add(id, key), KeyStore::Result::kOk);
  ASSERT_EQ(SecKeychainLock(keychain_), errSecSuccess);
  EXPECT_FALSE(store->IsUnlocked());
  std::string read;
  EXPECT_EQ(store->Read(id, &read), KeyStore::Result::kDenied);
  KeyChooser chooser(MakeStore());
  EXPECT_EQ(chooser.Get(absl::FromUnixSeconds(1800000000)), nullptr);
  ASSERT_EQ(SecKeychainUnlock(keychain_, 4, "test", true), errSecSuccess);
  std::vector<std::string> ids;
  store->ListKeyIds(&ids);
  EXPECT_EQ(ids, std::vector<std::string>{id});
}

// The whole way: the writer makes the key in the keychain and writes
// records; the reader reads them back with the key from the keychain.
TEST_F(KeychainKeyStoreTest, WriterAndReader) {
  const std::string dir = absl::StrCat(std::getenv("TEST_TMPDIR"), "/log");
  ASSERT_EQ(::mkdir(dir.c_str(), 0700), 0);
  ASSERT_OK(FileUtil::SetContents(absl::StrCat(dir, "/ENABLED"), ""));
  const std::string line = "{\"reading\":\"ためし\",\"output\":\"試し\"}";
  {
    TypingLogWriter writer(dir, MakeStore());
    EXPECT_TRUE(writer.AddEntry(1, line));
    writer.AddRevert(1);
    writer.Flush();
    EXPECT_EQ(writer.counts().written, 2);
  }
  std::vector<std::string> ids;
  ASSERT_EQ(MakeStore()->ListKeyIds(&ids), KeyStore::Result::kOk);
  ASSERT_EQ(ids.size(), 1);
  std::string log;
  for (const auto& entry : std::filesystem::directory_iterator(dir)) {
    if (absl::StartsWith(entry.path().filename().string(), "typing-")) {
      log += FileUtil::GetContents(entry.path().string()).value_or("");
    }
  }
  EXPECT_FALSE(absl::StrContains(log, "試し")) << log;
  EXPECT_TRUE(absl::StrContains(log, ids[0])) << log;
  auto store = MakeStore();
  LogReader reader(store.get());
  std::string plain;
  reader.Read(log, &plain);
  EXPECT_EQ(plain, absl::StrCat(line, "\n{\"revert\":1}\n"));
}

// Inside a test, the store never uses the default (login) keychain.
TEST(KeychainKeyStoreGuardTest, DefaultKeychainIsNotUsedInTests) {
  ASSERT_NE(std::getenv("TEST_TMPDIR"), nullptr);
  KeychainKeyStore store(KeychainKeyStore::Options{});
  EXPECT_FALSE(store.IsUnlocked());
  std::vector<std::string> ids;
  EXPECT_EQ(store.ListKeyIds(&ids), KeyStore::Result::kError);
  std::string key(kKeySize, 'k');
  EXPECT_EQ(store.Add(KeyId(key), key), KeyStore::Result::kError);
  EXPECT_EQ(store.Read(KeyId(key), &key), KeyStore::Result::kError);
}

}  // namespace
}  // namespace typing_log
}  // namespace mozc

#pragma clang diagnostic pop
