// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Loads the word lists for English mode on a background thread.

#ifndef MOZC_ENGLISH_ENGLISH_ENGINE_LOADER_H_
#define MOZC_ENGLISH_ENGLISH_ENGINE_LOADER_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>

#include "base/file_util.h"
#include "base/thread.h"
#include "english/english_engine.h"
#include "english/word_index.h"

namespace mozc {
namespace english {

// Use it from one thread only, the one that handles the converter's requests.
// The background thread builds new objects alone and hands them over finished,
// so no key waits for a lock.
class EnglishEngineLoader {
 public:
  // Nobody has this many words of their own; a wrong file must not cost
  // seconds. A larger english-personal.txt is not read.
  static constexpr size_t kMaxPersonalBytes = 2 * 1024 * 1024;

  // The loader of this process: the word list of the installed application and
  // english-personal.txt of the profile.
  static EnglishEngineLoader& Get();
  // Replaces it in tests. nullptr restores the real one.
  static void SetForTesting(EnglishEngineLoader* loader);

  EnglishEngineLoader(std::string dictionary_path, std::string personal_path);
  EnglishEngineLoader(const EnglishEngineLoader&) = delete;
  EnglishEngineLoader& operator=(const EnglishEngineLoader&) = delete;

  // Called when English mode starts. Loads the dictionary the first time and
  // the personal list when its file is new, changed or gone. Returns at once.
  void Start();

  // The newest finished engine, nullptr before the first one. Valid until the
  // next call of engine().
  const EnglishEngine* engine();

  void WaitForTesting();

 private:
  struct Loading {
    std::shared_ptr<const WordIndex> dictionary;
    std::unique_ptr<const EnglishEngine> engine;
    // Last member: destroyed first, which waits for the thread.
    std::optional<BackgroundFuture<void>> done;
  };

  const std::string dictionary_path_;
  const std::string personal_path_;
  std::optional<FileTimeStamp> personal_time_;
  bool started_ = false;
  std::shared_ptr<const WordIndex> dictionary_;
  std::unique_ptr<const EnglishEngine> engine_;
  std::unique_ptr<Loading> loading_;
};

}  // namespace english
}  // namespace mozc

#endif  // MOZC_ENGLISH_ENGLISH_ENGINE_LOADER_H_
