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

#include "english/english_engine_loader.h"

#include <cstddef>
#include <cstdint>
#include <ios>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "absl/log/log.h"
#include "absl/status/statusor.h"
#include "base/file_stream.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "english/english_engine.h"
#include "english/word_index.h"

namespace mozc {
namespace english {
namespace {

EnglishEngineLoader* g_loader_for_testing = nullptr;

std::string ReadFile(const std::string& path) {
  absl::StatusOr<std::string> data = FileUtil::GetContents(path);
  return data.ok() ? *std::move(data) : std::string();
}

// Like ReadFile, but a file larger than `max_bytes` is not read at all.
std::string ReadSmallFile(const std::string& path, size_t max_bytes) {
  InputFileStream ifs(path, std::ios::binary | std::ios::ate);
  if (!ifs) {
    return std::string();
  }
  const std::streamoff size = ifs.tellg();
  if (size < 0) {
    return std::string();
  }
  if (static_cast<uint64_t>(size) > max_bytes) {
    LOG(WARNING) << "english-personal.txt is too large and is ignored";
    return std::string();
  }
  std::string data(static_cast<size_t>(size), '\0');
  ifs.seekg(0, std::ios::beg);
  ifs.read(data.data(), size);
  data.resize(static_cast<size_t>(ifs.gcount()));
  return data;
}

}  // namespace

EnglishEngineLoader& EnglishEngineLoader::Get() {
  if (g_loader_for_testing != nullptr) {
    return *g_loader_for_testing;
  }
  // Never destroyed: the process may end while the thread is still loading.
  // The bundle rule of //mac:mozc_macos keeps the folder "generated".
  static EnglishEngineLoader* loader = new EnglishEngineLoader(
      FileUtil::JoinPath({SystemUtil::GetServerDirectory(), "English",
                          "generated", "frequency_dictionary_en_82_765.txt"}),
      FileUtil::JoinPath(SystemUtil::GetUserProfileDirectory(),
                         "english-personal.txt"));
  return *loader;
}

void EnglishEngineLoader::SetForTesting(EnglishEngineLoader* loader) {
  g_loader_for_testing = loader;
}

EnglishEngineLoader::EnglishEngineLoader(std::string dictionary_path,
                                         std::string personal_path)
    : dictionary_path_(std::move(dictionary_path)),
      personal_path_(std::move(personal_path)) {}

void EnglishEngineLoader::Start() {
  engine();  // Takes over a finished load.
  if (loading_ != nullptr) {
    return;
  }
  std::optional<FileTimeStamp> personal_time;
  if (const absl::StatusOr<FileTimeStamp> time =
          FileUtil::GetModificationTime(personal_path_);
      time.ok()) {
    personal_time = *time;
  }
  if (started_ && personal_time == personal_time_) {
    return;
  }
  started_ = true;
  personal_time_ = personal_time;

  loading_ = std::make_unique<Loading>();
  loading_->dictionary = dictionary_;
  loading_->done.emplace([loading = loading_.get(),
                          dictionary_path = dictionary_path_,
                          personal_path = personal_path_] {
    if (loading->dictionary == nullptr) {
      loading->dictionary = std::make_shared<const WordIndex>(
          ParseFrequencyList(ReadFile(dictionary_path)));
      LOG_IF(WARNING, loading->dictionary->size() == 0)
          << "No English word list; see tools/english/prepare_word_list.sh";
    }
    loading->engine = std::make_unique<const EnglishEngine>(
        loading->dictionary,
        std::make_shared<const WordIndex>(ParsePersonalList(
            ReadSmallFile(personal_path, kMaxPersonalBytes))));
  });
}

const EnglishEngine* EnglishEngineLoader::engine() {
  if (loading_ != nullptr && loading_->done->Ready()) {
    dictionary_ = std::move(loading_->dictionary);
    engine_ = std::move(loading_->engine);
    loading_.reset();
  }
  return engine_.get();
}

void EnglishEngineLoader::WaitForTesting() {
  if (loading_ != nullptr) {
    loading_->done->Wait();
  }
}

}  // namespace english
}  // namespace mozc
