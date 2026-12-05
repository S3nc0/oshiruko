// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Typing log: notices fixes made after a conversion was confirmed, from the
// keys the input method sees alone. It never reads the app's text.
//
// After a commit that the typing log wrote down, it counts the characters
// sent to the app since then (each commit's length and plain characters that
// went on to the app) and the Backspaces that went on to the app. When the
// Backspaces have gone back through the whole of a logged commit and the next
// thing is new input (a composition or a commit), that entry gets a revert
// record, the same as Undo writes. A commit that is only partly deleted keeps
// its entry. A reconverted selection that is exactly one of the last logged
// commits gets a revert record when the new choice is committed.
//
// The count lives in memory only: lengths, positions and entry ids, no text.
// Anything that makes it unreliable stops it and every entry is kept: a click,
// cursor movement, a shortcut, a field or app change, English or direct input,
// a private field, an idle minute, and any key it cannot account for.
// docs/typing_logger.md describes it for the user.

#ifndef MOZC_SESSION_TYPING_LOG_FIX_TRACKER_H_
#define MOZC_SESSION_TYPING_LOG_FIX_TRACKER_H_

#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

#include "absl/time/time.h"
#include "protocol/commands.pb.h"

namespace mozc {
namespace session {

class TypingLogFixTracker {
 public:
  // Longest pause between two keys while counting.
  static constexpr absl::Duration kIdleLimit = absl::Seconds(60);
  // Commits remembered while counting.
  static constexpr size_t kMaxCommits = 8;

  // What the session knows about one key or command besides the command.
  struct Step {
    absl::Time now;
    // A password field, private input, Secure Event Input, incognito mode or
    // a history setting that writes nothing.
    bool private_input = false;
    // English mode or direct input: keys that skip the converter.
    bool english = false;
    // Typing log entries written during this step (their revert ids).
    std::vector<uint64_t> logged_ids;
    // For CONVERT_REVERSE: the id of a recent entry whose text is exactly the
    // reconverted selection, or 0.
    uint64_t reconverted_id = 0;
    // The commit is exactly the text of the pending reconversion's entry
    // (a cancelled reconversion, or the same word chosen again).
    bool result_is_reconverted_text = false;
  };

  // Called after each key or session command with the command's input and
  // output. Returns the ids of the entries to revert.
  std::vector<uint64_t> Observe(const commands::Command& command,
                                const Step& step);

  // Forgets everything (counting and a pending reconversion).
  void Reset();

  // Whether keys are being counted: the client then reports clicks and
  // shortcuts that the converter does not see.
  bool counting() const { return !commits_.empty(); }
  bool reconversion_pending() const { return reconverted_id_ != 0; }
  uint64_t reconverted_id() const { return reconverted_id_; }

 private:
  struct Commit {
    int64_t start;                 // Position of its first character.
    std::vector<uint64_t> ids;     // Logged entries in it.
  };

  void StopCounting();
  void AddCommit(size_t chars, const std::vector<uint64_t>& ids);
  // New input: entries whose commit is gone entirely.
  void TakeDeleted(std::vector<uint64_t>* reverts);
  // Applies the output of a key or of a command that acts like one.
  void Account(const commands::Command& command, const Step& step,
               std::vector<uint64_t>* reverts);

  std::deque<Commit> commits_;
  // Caret position, in characters, relative to the first counted commit.
  int64_t caret_ = 0;
  absl::Time last_step_;
  uint64_t reconverted_id_ = 0;
};

}  // namespace session
}  // namespace mozc

#endif  // MOZC_SESSION_TYPING_LOG_FIX_TRACKER_H_
