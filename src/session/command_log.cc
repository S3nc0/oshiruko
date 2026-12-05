// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "session/command_log.h"

#include <string>

#include "absl/strings/str_cat.h"
#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"

namespace mozc {

std::string DescribeInputForLog(const commands::Input& input) {
  std::string out = absl::StrCat(
      "input type=", commands::Input::CommandType_Name(input.type()),
      " id=", input.id());
  if (input.has_command()) {
    absl::StrAppend(&out, " command=",
                    commands::SessionCommand::CommandType_Name(
                        input.command().type()));
  }
  if (input.has_key()) {
    absl::StrAppend(&out, " key=(hidden)");
  }
  if (input.has_config() || input.has_expected_config()) {
    absl::StrAppend(&out, " config=(hidden)");
  }
  return out;
}

std::string DescribeOutputForLog(const commands::Output& output) {
  return absl::StrCat(
      "output consumed=", output.consumed(), " result=", output.has_result(),
      " preedit=", output.has_preedit(),
      " candidates=", output.has_candidate_window(),
      " mode=", commands::CompositionMode_Name(output.mode()),
      " error=", commands::Output::ErrorCode_Name(output.error_code()));
}

std::string DescribeCommandForLog(const commands::Command& command) {
  return absl::StrCat(DescribeInputForLog(command.input()), " ",
                      DescribeOutputForLog(command.output()));
}

std::string DescribeRendererCommandForLog(
    const commands::RendererCommand& command) {
  return absl::StrCat(
      "renderer type=",
      commands::RendererCommand::CommandType_Name(command.type()),
      " visible=", command.visible(), " ",
      DescribeOutputForLog(command.output()));
}

}  // namespace mozc
