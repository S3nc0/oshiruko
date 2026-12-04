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
