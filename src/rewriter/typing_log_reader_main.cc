// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// The typing log reader tool; see typing_log_reader.h.

#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rewriter/typing_log_key_store.h"
#include "rewriter/typing_log_keychain.h"
#include "rewriter/typing_log_reader.h"

int main(int argc, char** argv) {
  const std::vector<std::string> args(argv + 1, argv + argc);
  return mozc::typing_log::ReaderMain(
      args,
      [](const std::string& keychain_path)
          -> std::unique_ptr<mozc::typing_log::KeyStore> {
        mozc::typing_log::KeychainKeyStore::Options options;
        // Run by the user: macOS may ask to allow reading the key.
        options.allow_ui = true;
        options.keychain_path = keychain_path;
        return std::make_unique<mozc::typing_log::KeychainKeyStore>(
            std::move(options));
      },
      std::cout, std::cerr);
}
