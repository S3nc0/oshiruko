// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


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
