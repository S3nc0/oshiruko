// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Short descriptions of commands for log lines. They hold the command types,
// ids and which parts are present, never a key, typed text, preedit,
// candidates, results or the text around the cursor.

#ifndef MOZC_SESSION_COMMAND_LOG_H_
#define MOZC_SESSION_COMMAND_LOG_H_

#include <string>

#include "protocol/commands.pb.h"
#include "protocol/renderer_command.pb.h"

namespace mozc {

std::string DescribeInputForLog(const commands::Input& input);
std::string DescribeOutputForLog(const commands::Output& output);
std::string DescribeCommandForLog(const commands::Command& command);
// For the candidate window process: the output inside holds the preedit and
// the candidates, so only flags are printed.
std::string DescribeRendererCommandForLog(
    const commands::RendererCommand& command);

}  // namespace mozc

#endif  // MOZC_SESSION_COMMAND_LOG_H_
