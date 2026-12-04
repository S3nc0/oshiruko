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

// English mode in the session (docs/design/english-mode.md). To the Japanese
// state machine English mode is ImeContext::DIRECT; `english_` holds the rest
// and exists only while English mode is on. session.cc calls in here from
// SendKey, TestSendKey, SendCommand and OutputMode.

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "english/english_engine.h"
#include "english/english_engine_loader.h"
#include "english/english_handler.h"
#include "english/learned_words.h"
#include "english/next_word.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/english_next_word_service.h"
#include "session/ime_context.h"
#include "session/keymap.h"
#include "session/session.h"
#include "session/zenz_text_privacy_analyzer.h"

namespace mozc {
namespace session {
namespace {

bool IsPasswordField(const ImeContext& context, const commands::Input& input) {
  // The key's own context, or the field type a SWITCH_INPUT_FIELD_TYPE set.
  return input.context().input_field_type() == commands::Context::PASSWORD ||
         context.composer().GetInputFieldType() == commands::Context::PASSWORD;
}

// Whether the user's own words may be used, or with `change` also counted.
bool MayUseLearnedWords(const ImeContext& context, const commands::Input& input,
                        bool change) {
  const config::Config& config = context.GetConfig();
  return config.english_learn_words() && !config.incognito_mode() &&
         !context.GetRequest().is_incognito_mode() &&
         !input.context().is_private_input() &&
         !IsPasswordField(context, input) &&
         (config.history_learning_level() == config::Config::DEFAULT_HISTORY ||
          (!change &&
           config.history_learning_level() == config::Config::READ_ONLY));
}

// Whether the next-word model may read this text at all: never in a password
// field or in incognito or private input. With Secure Event Input the client
// sends no key; the app list keeps those apps in direct input.
bool MayAskNextWord(const ImeContext& context, const commands::Input& input) {
  const config::Config& config = context.GetConfig();
  return config.english_suggestions() && !config.incognito_mode() &&
         !context.GetRequest().is_incognito_mode() &&
         !input.context().is_private_input() && !IsPasswordField(context, input);
}

// Same rhythm as the Zenz poll. A request that is not answered in time is
// dropped; the window closes by itself after kNextWordShownMsec.
constexpr uint32_t kNextWordPollMsec = 24;
constexpr int64_t kNextWordWaitMsec = 1000;
constexpr uint32_t kNextWordShownMsec = 5000;

void AttachNextWordCallback(uint32_t generation, uint32_t delay_msec,
                            commands::Output* output) {
  commands::Output::Callback* callback = output->mutable_callback();
  commands::SessionCommand* command = callback->mutable_session_command();
  command->set_type(commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD);
  command->set_live_conversion_generation(generation);
  callback->set_delay_millisec(delay_msec);
}

bool IsNextWordKey(const commands::KeyEvent& key) {
  // Shortcuts (Ctrl+Space, Cmd+,) are not typing. Shift is: "!" and "?" need it.
  for (const int modifier : key.modifier_keys()) {
    switch (modifier) {
      case commands::KeyEvent::SHIFT:
      case commands::KeyEvent::LEFT_SHIFT:
      case commands::KeyEvent::RIGHT_SHIFT:
      case commands::KeyEvent::CAPS:
      case commands::KeyEvent::KEY_DOWN:
      case commands::KeyEvent::KEY_UP:
        break;
      default:
        return false;
    }
  }
  if (key.special_key() == commands::KeyEvent::SPACE) {
    return true;
  }
  const uint32_t c = key.has_key_code() ? key.key_code() : 0;
  return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':';
}

english::EnglishHandler::Environment GetEnvironment(
    const ImeContext& context, const commands::Input& input) {
  english::EnglishHandler::Environment environment;
  environment.engine = english::EnglishEngineLoader::Get().engine();
  if (MayUseLearnedWords(context, input, /*change=*/false)) {
    environment.learned_words = &english::LearnedWords::Get();
  }
  environment.behind_letter = input.context().cursor_behind_letter();
  environment.password_field = IsPasswordField(context, input);
  return environment;
}

// Puts text that was committed first in front of the result of `output`.
void PrependResult(const commands::Result& first, commands::Output* output) {
  if (!first.has_value()) {
    return;
  }
  commands::Result* result = output->mutable_result();
  result->set_type(commands::Result::STRING);
  result->set_value(absl::StrCat(first.value(), result->value()));
  if (!output->consumed()) {
    // Clients ignore the rest of an unconsumed output.
    output->set_consumed(true);
    output->set_pass_key_to_application(true);
  }
}

}  // namespace

uint32_t Session::EnglishNextWordContextLength(
    const commands::Input& input) const {
  if (english_ == nullptr || !input.has_key() || !IsNextWordKey(input.key()) ||
      !MayAskNextWord(*context_, input)) {
    return 0;
  }
  return static_cast<uint32_t>(english::kNextWordContextChars);
}

void Session::RequestEnglishNextWord(commands::Command* command) {
  std::optional<std::string> trigger = english_->TakeNextWordTrigger();
  const commands::Input& input = command->input();
  if (!trigger.has_value() || !MayAskNextWord(*context_, input)) {
    return;
  }
  // The client sent the text before the cursor (and before the typed word).
  // The same structural filter as Zenz's context: addresses, paths,
  // credentials and secrets mean no request at all. It looks at the app text,
  // and at the app text with the typed word, which may be sensitive alone or
  // only together with the text before it ("example." + "com ").
  const std::string& before = input.context().zenz_preceding_text();
  const std::string text = absl::StrCat(before, *trigger);
  ZenzTextPrivacyAnalyzer analyzer;
  if ((!before.empty() &&
       analyzer.Analyze(before, ZenzTextPrivacyPolicy::kContext).sensitive()) ||
      analyzer.Analyze(text, ZenzTextPrivacyPolicy::kContext).sensitive()) {
    return;
  }
  std::optional<english::NextWordPrompt> prompt =
      english::BuildNextWordPrompt(text);
  if (!prompt.has_value()) {
    return;
  }
  const uint32_t generation =
      EnglishNextWordService::Get().Submit(std::move(prompt->text));
  english_->SetNextWordPending(generation, prompt->after_space,
                               absl::ToUnixMillis(Clock::GetAbslTime()));

  commands::Output* output = command->mutable_output();
  if (!output->consumed()) {
    // The key goes to the application, but the callback must reach the
    // client, which ignores the rest of an unconsumed output.
    output->set_consumed(true);
    output->set_pass_key_to_application(true);
  }
  AttachNextWordCallback(generation, kNextWordPollMsec, output);
}

bool Session::ApplyEnglishNextWord(commands::Command* command) {
  commands::Output* output = command->mutable_output();
  const uint32_t generation =
      command->input().command().live_conversion_generation();
  output->set_consumed(false);

  if (!english_->IsNextWordPending(generation)) {
    if (english_->ShowsIdleNextWords(generation)) {
      // Nobody used the list: close it.
      english_->CloseNextWords();
      output->set_consumed(true);
      english_->FillOutput(output);
    }
    // Otherwise stale: the text changed after the request.
    OutputMode(command);
    return true;
  }

  EnglishNextWordService& service = EnglishNextWordService::Get();
  if (std::optional<ZenzLiveResponse> response = service.TakeResult(generation);
      response.has_value()) {
    std::vector<english::NextWord> words;
    if (response->ok) {
      words = english::PickNextWords(
          response->value, english_->next_word_after_space(),
          english::EnglishEngineLoader::Get().engine());
    }
    english_->ClearNextWordPending();
    if (!words.empty()) {
      english_->ShowNextWords(generation, std::move(words));
      output->set_consumed(true);
      english_->FillOutput(output);
      AttachNextWordCallback(generation, kNextWordShownMsec, output);
    }
    OutputMode(command);
    return true;
  }

  const int64_t waited = absl::ToUnixMillis(Clock::GetAbslTime()) -
                         english_->next_word_issued_at_msec();
  if (waited >= kNextWordWaitMsec) {
    english_->ClearNextWordPending();
    service.Cancel(generation);
  } else {
    output->set_consumed(true);
    AttachNextWordCallback(generation, kNextWordPollMsec, output);
  }
  OutputMode(command);
  return true;
}

bool Session::WantsEnglishMode(const commands::Command& command) const {
  const commands::Input& input = command.input();
  return english_ != nullptr ||
         (input.has_key() && input.key().mode() == commands::ENGLISH) ||
         (input.has_command() &&
          input.command().type() ==
              commands::SessionCommand::SWITCH_COMPOSITION_MODE &&
          input.command().composition_mode() == commands::ENGLISH);
}

void Session::EnterEnglishMode(commands::Output* output) {
  if (english_ != nullptr) {
    return;
  }
  if (context_->state() != ImeContext::DIRECT) {
    // The same way out of Japanese mode as today's "A": commit and turn off.
    commands::Command off;
    off.mutable_input()->set_type(commands::Input::SEND_COMMAND);
    off.mutable_input()->mutable_command()->set_type(
        commands::SessionCommand::TURN_OFF_IME);
    SendCommand(&off);
    if (off.output().has_result()) {
      *output->mutable_result() = off.output().result();
    }
  }
  if (!context_->GetConfig().english_suggestions()) {
    return;
  }
  english_ = std::make_unique<english::EnglishHandler>();
  english::EnglishEngineLoader::Get().Start();
}

void Session::LearnEnglishWord(const commands::Input& input) {
  const std::string word = english_->TakeCommittedWord();
  const english::EnglishEngine* engine =
      english::EnglishEngineLoader::Get().engine();
  // Without the word list it is not known which words are new.
  if (word.empty() || engine == nullptr ||
      !MayUseLearnedWords(*context_, input, /*change=*/true)) {
    return;
  }
  const absl::string_view listed = engine->ListedForm(word);
  english::LearnedWords::Get().Learn(listed.empty() ? word : listed,
                                     !listed.empty());
}

// Runs `command` as if the session were in plain direct input, after the typed
// word is committed. Keeps English mode if the session is still in DIRECT.
bool Session::RunOutsideEnglishMode(commands::Command* command) {
  if (const uint32_t pending = english_->pending_next_word_generation();
      pending != 0) {
    EnglishNextWordService::Get().Cancel(pending);
  }
  english_->ClearNextWordPending();
  english_->CloseNextWords();
  commands::Output committed;
  english_->CommitTyped(&committed);
  LearnEnglishWord(command->input());
  std::unique_ptr<english::EnglishHandler> english = std::move(english_);

  bool result;
  if (command->input().has_key()) {
    // IMEOn would take it for the Japanese mode to turn on.
    command->mutable_input()->mutable_key()->clear_mode();
    result = SendKey(command);
  } else {
    result = SendCommand(command);
  }
  if (committed.has_result()) {
    result = true;
    PrependResult(committed.result(), command->mutable_output());
  }
  if (context_->state() == ImeContext::DIRECT) {
    english_ = std::move(english);
    OutputMode(command);
  }
  return result;
}

bool Session::SendKeyEnglish(commands::Command* command) {
  const commands::KeyEvent& key = command->input().key();
  commands::Output* output = command->mutable_output();

  if (english_ != nullptr && (key.special_key() == commands::KeyEvent::OFF ||
                              !context_->GetConfig().english_suggestions())) {
    if (const uint32_t pending = english_->pending_next_word_generation();
        pending != 0) {
      EnglishNextWordService::Get().Cancel(pending);
    }
    english_->CommitTyped(output);
    LearnEnglishWord(command->input());
    english_.reset();
    output->set_consumed(true);
    output->set_pass_key_to_application(key.special_key() !=
                                        commands::KeyEvent::OFF);
    OutputMode(command);
    return true;
  }

  const bool entered = english_ == nullptr;
  EnterEnglishMode(output);
  if (english_ == nullptr) {
    // The setting is off. Tell the client, and let the key be a plain key.
    output->set_consumed(true);
    output->set_pass_key_to_application(key.special_key() !=
                                        commands::KeyEvent::ON);
    OutputMode(command);
    return true;
  }
  // The client replays this key when the converter was restarted.
  if (key.special_key() == commands::KeyEvent::ON &&
      key.mode() == commands::ENGLISH) {
    output->set_consumed(true);
    OutputMode(command);
    return true;
  }

  keymap::DirectInputState::Commands key_command;
  if (context_->GetKeyMapManager().GetCommandDirect(key, &key_command) &&
      key_command != keymap::DirectInputState::NONE) {
    return RunOutsideEnglishMode(command);
  }

  const commands::Result left_over =
      entered ? output->result() : commands::Result();
  output->clear_result();
  const uint32_t pending = english_->pending_next_word_generation();
  english_->SendKey(key, GetEnvironment(*context_, command->input()), output);
  if (pending != 0 && !english_->IsNextWordPending(pending)) {
    // The text changed: the answer would be stale.
    EnglishNextWordService::Get().Cancel(pending);
  }
  if (english_->TakeCalculationOpened()) {
    // The calculator's list has no preedit either: it closes like an unused
    // next-word list.
    AttachNextWordCallback(english::EnglishHandler::kCalculationGeneration,
                           kNextWordShownMsec, output);
  }
  LearnEnglishWord(command->input());
  RequestEnglishNextWord(command);
  PrependResult(left_over, output);
  OutputMode(command);
  return true;
}

bool Session::TestSendKeyEnglish(commands::Command* command) const {
  const commands::KeyEvent& key = command->input().key();
  commands::Output* output = command->mutable_output();
  keymap::DirectInputState::Commands key_command;
  const bool bound =
      context_->GetKeyMapManager().GetCommandDirect(key, &key_command) &&
      key_command != keymap::DirectInputState::NONE;
  // Entering English mode is left to SendKey: a test must not change anything.
  output->set_consumed(
      bound || english_ == nullptr ||
      english_->WouldConsume(key, GetEnvironment(*context_, command->input())));
  OutputMode(command);
  return true;
}

bool Session::SendCommandEnglish(commands::Command* command) {
  const commands::SessionCommand& session_command = command->input().command();
  commands::Output* output = command->mutable_output();

  if (session_command.type() ==
          commands::SessionCommand::SWITCH_COMPOSITION_MODE &&
      session_command.composition_mode() == commands::ENGLISH) {
    EnterEnglishMode(output);
    output->set_consumed(true);
    if (english_ != nullptr) {
      english_->FillOutput(output);
    }
    OutputMode(command);
    return true;
  }

  switch (session_command.type()) {
    case commands::SessionCommand::APPLY_ENGLISH_NEXT_WORD:
      return ApplyEnglishNextWord(command);
    case commands::SessionCommand::SELECT_CANDIDATE:
    case commands::SessionCommand::HIGHLIGHT_CANDIDATE:
    case commands::SessionCommand::SUBMIT_CANDIDATE:
    case commands::SessionCommand::NONE:
    case commands::SessionCommand::GET_STATUS:
    case commands::SessionCommand::STOP_KEY_TOGGLING:
      break;
    default:
      // Anything else changes the text or where it goes: no next words.
      if (const uint32_t pending = english_->pending_next_word_generation();
          pending != 0) {
        EnglishNextWordService::Get().Cancel(pending);
      }
      english_->ClearNextWordPending();
      english_->CloseNextWords();
      break;
  }

  switch (session_command.type()) {
    case commands::SessionCommand::SUBMIT:
    case commands::SessionCommand::COMMIT_RAW_TEXT:
      english_->CommitTyped(output);
      break;
    case commands::SessionCommand::TURN_OFF_IME:
      english_->CommitTyped(output);
      LearnEnglishWord(command->input());
      english_.reset();
      break;
    case commands::SessionCommand::REVERT:
    case commands::SessionCommand::RESET_CONTEXT:
      english_->Clear();
      break;
    case commands::SessionCommand::SELECT_CANDIDATE:
    case commands::SessionCommand::HIGHLIGHT_CANDIDATE:
      if (!english_->HighlightRow(session_command.id(), output)) {
        english_->FillOutput(output);
      }
      break;
    case commands::SessionCommand::SUBMIT_CANDIDATE:
      if (!session_command.has_id() ||
          !english_->CommitRow(session_command.id(), output)) {
        english_->FillOutput(output);
      }
      break;
    case commands::SessionCommand::SWITCH_INPUT_FIELD_TYPE:
      // As in Japanese mode; a password field then gets no next words.
      context_->mutable_composer()->SetInputFieldType(
          command->input().context().input_field_type());
      english_->FillOutput(output);
      break;
    case commands::SessionCommand::NONE:
    case commands::SessionCommand::GET_STATUS:
    case commands::SessionCommand::STOP_KEY_TOGGLING:
      english_->FillOutput(output);
      break;
    case commands::SessionCommand::APPLY_LIVE_CONVERSION:
    case commands::SessionCommand::APPLY_ZENZ_LIVE_CORRECTION:
    case commands::SessionCommand::RESUME_COMMAND_SEQUENCE:
      // A late timer from Japanese mode. Clients ignore unconsumed output.
      output->set_consumed(false);
      OutputMode(command);
      return true;
    default:
      return RunOutsideEnglishMode(command);
  }
  if (english_ != nullptr) {
    LearnEnglishWord(command->input());
  }
  output->set_consumed(true);
  OutputMode(command);
  return true;
}

}  // namespace session
}  // namespace mozc
