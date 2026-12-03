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
