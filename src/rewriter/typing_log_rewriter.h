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


// Typing log rewriter: an opt-in, local-only log of confirmed conversions,
// written as JSON Lines for training a personal kana-kanji conversion model.
//
// Nothing is written unless the file
//   <user profile dir>/typing_log/ENABLED
// exists as a regular file of the user with no other hard link. Logs stay in that folder (one file per month, owner-only
// permissions). Incognito mode, any history learning level but the default,
// password fields, and anything that looks like an email address or a long
// number or is ASCII-only are skipped. "Clear user history" in the settings also deletes
// the logs. Lines are encrypted before they reach the disk, on a thread of
// their own (typing_log_writer.h). docs/typing_logger.md is the user guide.

#ifndef MOZC_REWRITER_TYPING_LOG_REWRITER_H_
#define MOZC_REWRITER_TYPING_LOG_REWRITER_H_

#include <cstdint>
#include <deque>
#include <memory>
#include <string>

#include "absl/strings/string_view.h"
#include "converter/segments.h"
#include "request/conversion_request.h"
#include "rewriter/rewriter_interface.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_key_store.h"
#include "rewriter/typing_log_writer.h"

namespace mozc {

class TypingLogRewriter : public RewriterInterface {
 public:
  TypingLogRewriter();
  // For tests: write logs under `log_dir` instead of the profile directory,
  // with keys from `store` (the default store if not given).
  explicit TypingLogRewriter(std::string log_dir);
  TypingLogRewriter(std::string log_dir,
                    std::unique_ptr<typing_log::KeyStore> store);

  // Never changes candidates.
  int capability(const ConversionRequest& request) const override {
    return NOT_AVAILABLE;
  }
  bool Rewrite(const ConversionRequest& request,
               Segments* segments) const override {
    return false;
  }

  // Called after the user confirms a conversion.
  void Finish(const ConversionRequest& request,
              const Segments& segments) override;

  // Called when the user undoes the last confirmation.
  void Revert(const Segments& segments) override;

  // Called instead of Revert() when the confirmation is undone but its
  // learning is kept ("keep learning after undo"). Writes the same record.
  void NotifyUndone(const Segments& segments) override;

  // Called on "clear user history": deletes every log file.
  void Clear() override;

  // Exposed for tests.
  static bool LooksSensitive(absl::string_view text);
  static std::string JsonEscape(absl::string_view text);
  TypingLogWriter& writer_for_testing() { return *writer_; }

 private:
  // The number checks alone; used on each segment.
  static bool LooksLikeNumber(absl::string_view text);
  // `half` has gone through the full-width conversion.
  static bool HasNumberPattern(absl::string_view half);
  static bool HasDigitRun(absl::string_view text);
  static bool HasSeparatedNumber(absl::string_view text);

  bool IsEnabled() const;
  // Returns false if the committed text must not appear in the log.
  bool MaybeLog(const ConversionRequest& request, const Segments& segments);
  std::string GetContext(const Segments& segments) const;
  // Writes {"revert":id} if `revert_id` was logged and can still be undone.
  void LogRevert(uint64_t revert_id);

  const std::string log_dir_;
  const std::unique_ptr<TypingLogWriter> writer_;
  // End of the text logged since the last commit that was kept out of the log.
  std::string logged_text_;
  // Logged (queued) commits that can still be undone.
  std::deque<uint64_t> logged_ids_;
};

}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_REWRITER_H_
