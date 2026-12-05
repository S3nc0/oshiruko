// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "session/typing_log_fix_tracker.h"

#include <cstddef>
#include <cstdint>
#include <vector>

#include "absl/algorithm/container.h"
#include "base/util.h"
#include "protocol/commands.pb.h"

namespace mozc {
namespace session {
namespace {

using ::mozc::commands::KeyEvent;
using ::mozc::commands::SessionCommand;

// Control and Option (Command keys never reach the converter; the macOS
// client reports them with STOP_TYPING_LOG_FIX_TRACKING).
constexpr uint32_t kShortcutModifiers =
    KeyEvent::CTRL | KeyEvent::ALT | KeyEvent::LEFT_CTRL |
    KeyEvent::LEFT_ALT | KeyEvent::RIGHT_CTRL | KeyEvent::RIGHT_ALT;

bool HasShortcutModifier(const KeyEvent& key) {
  for (const int modifier : key.modifier_keys()) {
    if ((static_cast<uint32_t>(modifier) & kShortcutModifiers) != 0) {
      return true;
    }
  }
  return false;
}

bool HasResult(const commands::Output& output) {
  return output.has_result() && !output.result().value().empty();
}

bool IsComposing(const commands::Output& output) {
  return output.has_preedit() && output.preedit().segment_size() > 0;
}

}  // namespace

std::vector<uint64_t> TypingLogFixTracker::Observe(
    const commands::Command& command, const Step& step) {
  std::vector<uint64_t> reverts;
  const commands::Output& output = command.output();
  const bool has_result = HasResult(output);

  if (counting() && step.now - last_step_ > kIdleLimit) {
    StopCounting();
  }
  last_step_ = step.now;

  // A reconversion ends with a commit (the new choice) or without one. The
  // same text again keeps the entry, unless it was logged again just now.
  if (reconverted_id_ != 0) {
    if (has_result && !step.private_input &&
        (!step.result_is_reconverted_text || !step.logged_ids.empty())) {
      reverts.push_back(reconverted_id_);
    }
    if (has_result || !IsComposing(output) || step.private_input) {
      reconverted_id_ = 0;
    }
  }

  if (step.private_input || step.english) {
    StopCounting();
    return reverts;
  }

  const commands::Input& input = command.input();
  if (input.has_command()) {
    switch (input.command().type()) {
      case SessionCommand::CONVERT_REVERSE:
        // The selection replaces text somewhere else: counting starts again
        // with the new choice. Each reconversion stands for itself: one of
        // other text drops what an earlier one was waiting for.
        StopCounting();
        reconverted_id_ = IsComposing(output) ? step.reconverted_id : 0;
        return reverts;
      case SessionCommand::NONE:
      case SessionCommand::GET_STATUS:
      case SessionCommand::APPLY_LIVE_CONVERSION:
      case SessionCommand::APPLY_ZENZ_LIVE_CORRECTION:
        // Timers and queries: they change the preedit at most.
        Account(command, step, &reverts);
        return reverts;
      default:
        // SUBMIT (a click or a field change commits the composition), the
        // candidate window's mouse commands, mode switches, Undo, ...
        StopCounting();
        return reverts;
    }
  }
  if (!input.has_key()) {
    StopCounting();
    return reverts;
  }
  Account(command, step, &reverts);
  return reverts;
}

void TypingLogFixTracker::Account(const commands::Command& command,
                                  const Step& step,
                                  std::vector<uint64_t>* reverts) {
  const commands::Output& output = command.output();
  const bool has_result = HasResult(output);
  if (output.has_deletion_range() || output.pass_key_to_application() ||
      (has_result && output.result().cursor_offset() != 0)) {
    // The converter deleted text itself (Undo), or a key went on to the app
    // as well, or the caret is not after the commit.
    StopCounting();
    return;
  }
  const bool is_key = command.input().has_key();
  const KeyEvent& key = command.input().key();
  if (is_key && HasShortcutModifier(key)) {
    StopCounting();
    return;
  }

  if (counting() && (has_result || IsComposing(output))) {
    TakeDeleted(reverts);
  }
  if (has_result) {
    AddCommit(Util::CharsLen(output.result().value()), step.logged_ids);
  }
  if (!is_key || output.consumed() || !counting()) {
    return;
  }

  // The key went on to the app.
  if (key.has_special_key()) {
    switch (key.special_key()) {
      case KeyEvent::BACKSPACE:
        --caret_;
        return;
      case KeyEvent::SPACE:
        ++caret_;
        return;
      default:
        // Arrows, Enter (a new line, or a sent message), Tab, Delete, ...
        StopCounting();
        return;
    }
  }
  if (key.has_key_code()) {
    if (key.key_code() > 0x20 && key.key_code() < 0x7f) {
      ++caret_;
    } else {
      StopCounting();
    }
    return;
  }
  if (key.has_key_string()) {
    StopCounting();
  }
  // Shift alone changes no text.
}

void TypingLogFixTracker::TakeDeleted(std::vector<uint64_t>* reverts) {
  while (!commits_.empty() && commits_.back().start >= caret_) {
    reverts->insert(reverts->end(), commits_.back().ids.begin(),
                    commits_.back().ids.end());
    commits_.pop_back();
  }
  if (absl::c_none_of(commits_, [](const Commit& c) { return !c.ids.empty(); })) {
    StopCounting();
  }
}

void TypingLogFixTracker::AddCommit(size_t chars,
                                    const std::vector<uint64_t>& ids) {
  if (commits_.empty()) {
    if (ids.empty()) {
      return;  // Nothing logged to take back.
    }
    caret_ = 0;
  }
  commits_.push_back({caret_, ids});
  caret_ += static_cast<int64_t>(chars);
  while (commits_.size() > kMaxCommits) {
    commits_.pop_front();
  }
  if (absl::c_none_of(commits_, [](const Commit& c) { return !c.ids.empty(); })) {
    StopCounting();
  }
}

void TypingLogFixTracker::StopCounting() {
  commits_.clear();
  caret_ = 0;
}

void TypingLogFixTracker::Reset() {
  StopCounting();
  reconverted_id_ = 0;
}

}  // namespace session
}  // namespace mozc
