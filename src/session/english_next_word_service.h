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


// Runs English next-word requests off the key path: one worker thread for the
// whole converter process, latest request only (ZenzLiveCorrector), sent to
// the English scorer (mozc_zenz_scorer --english-next-word). Sessions poll
// with the generation that Submit returned; a superseded generation never gets
// a result. Nothing here keeps the text after the request is done.

#ifndef MOZC_SESSION_ENGLISH_NEXT_WORD_SERVICE_H_
#define MOZC_SESSION_ENGLISH_NEXT_WORD_SERVICE_H_

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "session/zenz_live_corrector.h"

namespace mozc {
namespace session {

class EnglishNextWordService {
 public:
  // How long the scorer may take for one request.
  static constexpr uint32_t kRequestTimeoutMsec = 1000;

  static EnglishNextWordService& Get();

  // Tests: the next Submit uses `client` instead of the English scorer. Stops
  // the current worker first.
  static void SetClientForTesting(std::unique_ptr<ZenzClient> client);

  // Replaces any waiting request and asks a running one to stop. Returns the
  // generation to poll with. Never waits for the model.
  uint32_t Submit(std::string prompt);

  // The scorer's answer for `generation`, once. nullopt while it is not there
  // yet, and always for a generation that is no longer the latest.
  std::optional<ZenzLiveResponse> TakeResult(uint32_t generation);

  // Drops `generation` if it is still the latest: its result is discarded.
  void Cancel(uint32_t generation);

 private:
  EnglishNextWordService() = default;

  std::mutex mu_;
  uint32_t latest_ = 0;
  std::unique_ptr<ZenzClient> client_for_testing_;
  std::unique_ptr<ZenzLiveCorrector> corrector_;
};

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_ENGLISH_NEXT_WORD_SERVICE_H_
