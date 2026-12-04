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

#include "session/command_log.h"

#include <string>

#include "absl/strings/match.h"
#include "protocol/commands.pb.h"
#include "protocol/config.pb.h"
#include "protocol/renderer_command.pb.h"
#include "testing/gunit.h"

namespace mozc {
namespace {

// An English mode key, with made-up text everywhere a command can carry it.
commands::Command MakeCommand() {
  commands::Command command;
  commands::Input* input = command.mutable_input();
  input->set_type(commands::Input::SEND_KEY);
  input->set_id(42);
  input->mutable_key()->set_key_code('q');
  input->mutable_key()->set_key_string("qzxjv");
  input->mutable_key()->set_mode(commands::ENGLISH);
  input->mutable_command()->set_type(commands::SessionCommand::SUBMIT);
  input->mutable_command()->set_text("qzxjvtext");
  input->mutable_context()->set_preceding_text("qzxjvbefore");
  input->mutable_context()->set_following_text("qzxjvafter");

  commands::Output* output = command.mutable_output();
  output->set_consumed(true);
  output->set_mode(commands::ENGLISH);
  output->mutable_result()->set_value("qzxjvresult");
  output->mutable_result()->set_key("qzxjvkey");
  output->mutable_preedit()->add_segment()->set_value("qzxjvpreedit");
  output->mutable_candidate_window()->add_candidate()->set_value(
      "qzxjvcandidate");
  return command;
}

TEST(CommandLogTest, HoldsNoTypedTextOrKey) {
  const commands::Command command = MakeCommand();
  for (const std::string& line : {DescribeCommandForLog(command),
                                  DescribeInputForLog(command.input()),
                                  DescribeOutputForLog(command.output())}) {
    EXPECT_FALSE(absl::StrContains(line, "qzxjv")) << line;
    EXPECT_FALSE(absl::StrContains(line, "113")) << line;  // 'q'
    EXPECT_FALSE(absl::StrContains(line, "key_code")) << line;
  }
  EXPECT_EQ(DescribeCommandForLog(command),
            "input type=SEND_KEY id=42 command=SUBMIT key=(hidden) output "
            "consumed=1 result=1 preedit=1 candidates=1 mode=ENGLISH "
            "error=SESSION_SUCCESS");
}

TEST(CommandLogTest, RendererCommandHoldsNoText) {
  commands::RendererCommand renderer;
  renderer.set_type(commands::RendererCommand::UPDATE);
  renderer.set_visible(true);
  *renderer.mutable_output() = MakeCommand().output();
  renderer.mutable_output()->mutable_candidate_window()
      ->mutable_usages()->add_information()->set_title("qzxjvusage");
  const std::string line = DescribeRendererCommandForLog(renderer);
  EXPECT_FALSE(absl::StrContains(line, "qzxjv")) << line;
  EXPECT_EQ(line,
            "renderer type=UPDATE visible=1 output consumed=1 result=1 "
            "preedit=1 candidates=1 mode=ENGLISH error=SESSION_SUCCESS");
}

TEST(CommandLogTest, HidesConfig) {
  commands::Input input;
  input.set_type(commands::Input::SET_CONFIG);
  input.mutable_config()->set_custom_keymap_table("qzxjvtable");
  const std::string line = DescribeInputForLog(input);
  EXPECT_FALSE(absl::StrContains(line, "qzxjv")) << line;
  EXPECT_EQ(line, "input type=SET_CONFIG id=0 config=(hidden)");
}

}  // namespace
}  // namespace mozc
