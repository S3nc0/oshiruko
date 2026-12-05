// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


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
