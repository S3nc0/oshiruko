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

#include <memory>
#include <string>
#include <utility>

#include "absl/strings/str_cat.h"
#include "absl/strings/string_view.h"
#include "english/english_engine.h"
#include "english/english_engine_loader.h"
#include "english/english_handler.h"
#include "english/learned_words.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "session/ime_context.h"
#include "session/keymap.h"
#include "session/session.h"

namespace mozc {
namespace session {
namespace {

// Whether the user's own words may be used, or with `change` also counted.
bool MayUseLearnedWords(const ImeContext& context, const commands::Input& input,
                        bool change) {
  const config::Config& config = context.GetConfig();
  return config.english_learn_words() && !config.incognito_mode() &&
         !context.GetRequest().is_incognito_mode() &&
         !input.context().is_private_input() &&
         input.context().input_field_type() != commands::Context::PASSWORD &&
         (config.history_learning_level() == config::Config::DEFAULT_HISTORY ||
          (!change &&
           config.history_learning_level() == config::Config::READ_ONLY));
}

english::EnglishHandler::Environment GetEnvironment(
    const ImeContext& context, const commands::Input& input) {
  english::EnglishHandler::Environment environment;
  environment.engine = english::EnglishEngineLoader::Get().engine();
  if (MayUseLearnedWords(context, input, /*change=*/false)) {
    environment.learned_words = &english::LearnedWords::Get();
  }
  environment.behind_letter = input.context().cursor_behind_letter();
  environment.password_field =
      input.context().input_field_type() == commands::Context::PASSWORD;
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
  english_->SendKey(key, GetEnvironment(*context_, command->input()), output);
  LearnEnglishWord(command->input());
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
    case commands::SessionCommand::NONE:
    case commands::SessionCommand::GET_STATUS:
    case commands::SessionCommand::STOP_KEY_TOGGLING:
    case commands::SessionCommand::SWITCH_INPUT_FIELD_TYPE:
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
