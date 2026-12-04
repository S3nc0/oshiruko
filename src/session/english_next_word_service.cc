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


#include "session/english_next_word_service.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

#include "absl/time/clock.h"
#include "session/zenz_client_factory.h"
#include "session/zenz_live_corrector.h"

namespace mozc {
namespace session {

EnglishNextWordService& EnglishNextWordService::Get() {
  // Never destroyed: the worker must not be joined during process exit.
  static EnglishNextWordService* const service = new EnglishNextWordService();
  return *service;
}

void EnglishNextWordService::SetClientForTesting(
    std::unique_ptr<ZenzClient> client) {
  EnglishNextWordService& service = Get();
  std::unique_ptr<ZenzLiveCorrector> old;
  {
    const std::lock_guard<std::mutex> lock(service.mu_);
    old = std::move(service.corrector_);
    service.client_for_testing_ = std::move(client);
  }
  // Joins the old worker outside the lock.
  old.reset();
}

uint32_t EnglishNextWordService::Submit(std::string prompt) {
  const std::lock_guard<std::mutex> lock(mu_);
  if (corrector_ == nullptr) {
    corrector_ = std::make_unique<ZenzLiveCorrector>(
        client_for_testing_ != nullptr ? std::move(client_for_testing_)
                                       : CreateEnglishNextWordClient());
  }
  ZenzLiveRequest request;
  request.generation = ++latest_;
  request.prompt = std::move(prompt);
  request.timeout_msec = kRequestTimeoutMsec;
  request.max_output_chars = 1024;
  request.issued_at = absl::Now();
  corrector_->Submit(std::move(request));
  return latest_;
}

std::optional<ZenzLiveResponse> EnglishNextWordService::TakeResult(
    uint32_t generation) {
  const std::lock_guard<std::mutex> lock(mu_);
  // ZenzLiveCorrector drops a result asked for with another generation, so a
  // late poll of an older request must not reach it.
  if (generation != latest_ || corrector_ == nullptr) {
    return std::nullopt;
  }
  return corrector_->TakeResult(generation);
}

void EnglishNextWordService::Cancel(uint32_t generation) {
  const std::lock_guard<std::mutex> lock(mu_);
  if (generation == latest_ && corrector_ != nullptr) {
    corrector_->CancelPending();
  }
}

}  // namespace session
}  // namespace mozc
