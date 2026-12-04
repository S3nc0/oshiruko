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


#ifndef MOZC_TESTING_LOG_CAPTURE_H_
#define MOZC_TESTING_LOG_CAPTURE_H_

#include <string>

#include "absl/base/thread_annotations.h"
#include "absl/flags/declare.h"
#include "absl/flags/flag.h"
#include "absl/log/log_entry.h"
#include "absl/log/log_sink.h"
#include "absl/log/log_sink_registry.h"
#include "absl/strings/str_cat.h"
#include "absl/synchronization/mutex.h"

ABSL_DECLARE_FLAG(int, v);

namespace mozc {
namespace testing {

// Oshiruko: collects every log line, whatever its severity, while it lives,
// with --v set to `verbose_level`. The sink is removed and --v restored in the
// destructor, so a failed ASSERT cannot leave a dangling sink behind.
class ScopedLogCapture : public absl::LogSink {
 public:
  explicit ScopedLogCapture(int verbose_level)
      : saved_v_(absl::GetFlag(FLAGS_v)) {
    absl::SetFlag(&FLAGS_v, verbose_level);
    absl::AddLogSink(this);
  }
  ScopedLogCapture(const ScopedLogCapture&) = delete;
  ScopedLogCapture& operator=(const ScopedLogCapture&) = delete;
  ~ScopedLogCapture() override {
    absl::RemoveLogSink(this);
    absl::SetFlag(&FLAGS_v, saved_v_);
  }

  void Send(const absl::LogEntry& entry) override {
    absl::MutexLock lock(mutex_);
    absl::StrAppend(&text_, entry.text_message(), "\n");
  }

  std::string text() const {
    absl::MutexLock lock(mutex_);
    return text_;
  }

 private:
  const int saved_v_;
  mutable absl::Mutex mutex_;
  std::string text_ ABSL_GUARDED_BY(mutex_);
};

}  // namespace testing
}  // namespace mozc

#endif  // MOZC_TESTING_LOG_CAPTURE_H_
