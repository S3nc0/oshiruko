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

// Debug Utilities for Qt.
#include "gui/base/debug_util.h"

#include "absl/log/log.h"
#include "absl/strings/string_view.h"

namespace mozc {
namespace gui {

void DebugUtil::MessageHandler(QtMsgType type,
                               const QMessageLogContext &context,
                               const QString &q_msg) {
  // Oshiruko: Qt messages can quote text from a window (a field's contents, a
  // file name), so only where the message came from and its size are logged.
  // context.file is a source file name of the code that sent the message.
  const int msg_bytes = q_msg.toUtf8().size();
  const char *source_file = context.file != nullptr ? context.file : "?";
  const int source_line = context.line;
  switch (type) {
    case QtDebugMsg:
      LOG(INFO) << "Qt debug message, bytes: " << msg_bytes << " at "
                << source_file << ":" << source_line;
      break;
    case QtWarningMsg:
      LOG(WARNING) << "Qt warning, bytes: " << msg_bytes << " at "
                   << source_file << ":" << source_line;
      break;
    case QtCriticalMsg:
      LOG(ERROR) << "Qt critical message, bytes: " << msg_bytes << " at "
                 << source_file << ":" << source_line;
      break;
    case QtFatalMsg:
      LOG(FATAL) << "Qt fatal message, bytes: " << msg_bytes << " at "
                 << source_file << ":" << source_line;
      break;
#if QT_VERSION >= QT_VERSION_CHECK(5, 5, 0)
    case QtInfoMsg:
      LOG(INFO) << "Qt info message, bytes: " << msg_bytes << " at "
                << source_file << ":" << source_line;
      break;
#endif  // Qt 5.5+
  }
}

}  // namespace gui
}  // namespace mozc
