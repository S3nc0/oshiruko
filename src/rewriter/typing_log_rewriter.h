// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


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
#include <vector>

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

  // For noticing fixes made after a commit (session/typing_log_fix_tracker.h).
  // Nothing here is written down or kept beyond the last few entries' ids.
  std::vector<uint64_t> TakeNewTypingLogIds() override;
  std::vector<uint64_t> FindRecentTypingLogIds(
      absl::string_view value) const override;
  bool IsTypingLogOn() const override { return IsEnabled(); }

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
  // Entries written since the session last asked (TakeNewTypingLogIds).
  std::vector<uint64_t> new_ids_;
  // The last few entries: id and a fingerprint of the output (not the text).
  struct RecentEntry {
    uint64_t id;
    uint64_t fingerprint;
  };
  std::deque<RecentEntry> recent_;
};

}  // namespace mozc

#endif  // MOZC_REWRITER_TYPING_LOG_REWRITER_H_
