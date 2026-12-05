// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause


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
