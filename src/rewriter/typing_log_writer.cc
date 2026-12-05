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

#include "rewriter/typing_log_writer.h"

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <thread>  // NOLINT
#include <utility>
#include <vector>

#include "absl/base/no_destructor.h"
#include "absl/base/thread_annotations.h"
#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/log.h"
#include "absl/strings/match.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "absl/synchronization/mutex.h"
#include "absl/time/time.h"
#include "base/clock.h"
#include "rewriter/typing_log_crypto.h"
#include "rewriter/typing_log_key_chooser.h"
#include "rewriter/typing_log_key_store.h"

#ifdef _WIN32
#include <filesystem>
#include <system_error>

#include "base/file_util.h"
#else  // _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif  // _WIN32

namespace mozc {
namespace {

constexpr absl::string_view kEnabledFlag = "ENABLED";
constexpr absl::string_view kFilePrefix = "typing-";
constexpr absl::string_view kFileSuffix = ".jsonl";
// A file being converted. It holds encrypted lines only.
constexpr absl::string_view kTempSuffix = ".jsonl.new";

bool IsLogFileName(absl::string_view name) {
  return name.size() > kFilePrefix.size() + kFileSuffix.size() &&
         absl::StartsWith(name, kFilePrefix) &&
         absl::EndsWith(name, kFileSuffix);
}

bool IsTempFileName(absl::string_view name) {
  return name.size() > kFilePrefix.size() + kTempSuffix.size() &&
         absl::StartsWith(name, kFilePrefix) &&
         absl::EndsWith(name, kTempSuffix);
}

// typing-2026-12.jsonl -> typing-2026-12-k<key id>.jsonl
std::string KeyFileName(absl::string_view name, absl::string_view key_id) {
  absl::ConsumeSuffix(&name, kFileSuffix);
  return absl::StrCat(name, "-k", key_id, kFileSuffix);
}

struct Registry {
  absl::Mutex mutex;
  absl::flat_hash_set<TypingLogWriter*> writers ABSL_GUARDED_BY(mutex);
};

Registry& GetRegistry() {
  static absl::NoDestructor<Registry> registry;
  return *registry;
}

#ifndef _WIN32
class ScopedFd {
 public:
  explicit ScopedFd(int fd) : fd_(fd) {}
  ScopedFd(const ScopedFd&) = delete;
  ScopedFd& operator=(const ScopedFd&) = delete;
  ~ScopedFd() {
    if (fd_ >= 0) {
      ::close(fd_);
    }
  }
  bool ok() const { return fd_ >= 0; }
  int get() const { return fd_; }

 private:
  const int fd_;
};

// Locks the log folder against the other writers of this and other processes
// while files are converted, appended to or deleted.
class ScopedFolderLock {
 public:
  explicit ScopedFolderLock(int dir) : dir_(dir) {
    while (::flock(dir_, LOCK_EX) != 0 && errno == EINTR) {
    }
  }
  ScopedFolderLock(const ScopedFolderLock&) = delete;
  ScopedFolderLock& operator=(const ScopedFolderLock&) = delete;
  ~ScopedFolderLock() { ::flock(dir_, LOCK_UN); }

 private:
  const int dir_;
};

// Opens the log folder. Fails if it is a symbolic link, because the target may
// be a shared or synced folder, or if it belongs to another user.
int OpenLogDir(const std::string& log_dir) {
  const int fd =
      ::open(log_dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) {
    return -1;
  }
  struct stat st;
  if (::fstat(fd, &st) != 0 || st.st_uid != ::geteuid()) {
    ::close(fd);
    return -1;
  }
  return fd;
}

// Opens the log folder only if logging is on: `ENABLED` must be a regular file
// of the user with no other name (a hard link could point at a file that
// someone else controls). Writing goes through the returned folder, so the
// switch and the log file are checked in the same folder.
int OpenEnabledLogDir(const std::string& log_dir) {
  const int fd = OpenLogDir(log_dir);
  if (fd < 0) {
    return -1;
  }
  struct stat st;
  if (::fstatat(fd, std::string(kEnabledFlag).c_str(), &st,
                AT_SYMLINK_NOFOLLOW) != 0 ||
      !S_ISREG(st.st_mode) || st.st_uid != ::geteuid() || st.st_nlink != 1) {
    ::close(fd);
    return -1;
  }
  return fd;
}

// A log file may be read or written only if it is a regular file of the user
// with no second name.
bool IsUsableFile(const struct stat& st) {
  return S_ISREG(st.st_mode) && st.st_uid == ::geteuid() && st.st_nlink == 1;
}

int64_t ChangeTimeNs(const struct stat& st) {
#ifdef __APPLE__
  return static_cast<int64_t>(st.st_ctimespec.tv_sec) * 1000000000 +
         st.st_ctimespec.tv_nsec;
#else   // __APPLE__
  return static_cast<int64_t>(st.st_ctim.tv_sec) * 1000000000 +
         st.st_ctim.tv_nsec;
#endif  // __APPLE__
}

bool WriteAll(int fd, absl::string_view data) {
  size_t written = 0;
  while (written < data.size()) {
    const ssize_t n =
        ::write(fd, data.data() + written, data.size() - written);
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      return false;
    }
    written += n;
  }
  return true;
}

// Reads a log file. False if it is missing (*missing is set) or must not be
// used.
bool ReadLogFile(int dir, const std::string& name, std::string* content,
                 struct stat* st, bool* missing) {
  *missing = false;
  // O_NONBLOCK keeps a FIFO with this name from blocking the writer.
  const ScopedFd fd(::openat(dir, name.c_str(),
                             O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC));
  if (!fd.ok()) {
    *missing = errno == ENOENT;
    return false;
  }
  if (::fstat(fd.get(), st) != 0 || !IsUsableFile(*st)) {
    return false;
  }
  // An old file may hold plain lines: room for all of it at once, so that
  // growing leaves no copy behind, and the read buffer is wiped.
  typing_log::Wipe(content);
  content->reserve(static_cast<size_t>(st->st_size) + 1);
  char buf[65536];
  bool ok = true;
  while (true) {
    const ssize_t n = ::read(fd.get(), buf, sizeof(buf));
    if (n < 0 && errno == EINTR) {
      continue;
    }
    if (n <= 0) {
      ok = n == 0;
      break;
    }
    content->append(buf, n);
  }
  typing_log::WipeBytes(buf, sizeof(buf));
  return ok;
}

// Writes `data` to a new file and renames it over `name`, so that the file
// always has either all of its old or all of its new lines. `data` holds
// encrypted lines only.
bool ReplaceFile(int dir, const std::string& name, absl::string_view data) {
  const std::string temp = absl::StrCat(name, ".new");
  struct stat st;
  if (::fstatat(dir, temp.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0) {
    // Left by a conversion that stopped half way.
    if (!S_ISREG(st.st_mode) || st.st_uid != ::geteuid() ||
        ::unlinkat(dir, temp.c_str(), 0) != 0) {
      return false;
    }
  }
  bool ok = false;
  {
    const ScopedFd fd(
        ::openat(dir, temp.c_str(),
                 O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    ok = fd.ok() && ::fchmod(fd.get(), 0600) == 0 && WriteAll(fd.get(), data) &&
         ::fsync(fd.get()) == 0;
  }
  // The old file must still be one that may be replaced.
  if (ok && (::fstatat(dir, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
             !IsUsableFile(st))) {
    ok = false;
  }
  if (ok && ::renameat(dir, temp.c_str(), dir, name.c_str()) == 0) {
    ::fsync(dir);
    return true;
  }
  ::unlinkat(dir, temp.c_str(), 0);
  return false;
}

std::vector<std::string> ListNames(int dir) {
  std::vector<std::string> names;
  const int list_fd = ::dup(dir);
  DIR* const list = list_fd < 0 ? nullptr : ::fdopendir(list_fd);
  if (list == nullptr) {
    if (list_fd >= 0) {
      ::close(list_fd);
    }
    return names;
  }
  ::rewinddir(list);
  while (const struct dirent* entry = ::readdir(list)) {
    names.emplace_back(entry->d_name);
  }
  ::closedir(list);
  std::sort(names.begin(), names.end());
  return names;
}
#endif  // !_WIN32

}  // namespace

class TypingLogWriter::Core : public std::enable_shared_from_this<Core> {
 public:
  Core(std::string log_dir, std::unique_ptr<typing_log::KeyStore> store);
  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;
  ~Core();

  bool AddEntry(uint64_t id, std::string line);
  void AddRevert(uint64_t id);
  void Clear();
  void Flush();
  // Stops the thread: waits at most `wait` for it to write what is queued.
  void Stop(absl::Duration wait);
  Counts counts() const;

 private:
  struct Item {
    bool revert = false;
    uint64_t id = 0;
    std::string line;
    uint64_t generation = 0;
  };

  // What the writer knows about a log file, valid while the file has the
  // same inode, size and change time.
  struct FileState {
    uint64_t ino = 0;
    int64_t size = 0;
    int64_t ctime_ns = 0;
    std::string key_id;     // Key of its first record; "" if it has none.
    uint64_t last_seq = 0;  // Highest number of a record of `key_id`.
    bool ends_with_newline = true;
  };

  bool Push(Item item) ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  void WipeQueue() ABSL_EXCLUSIVE_LOCKS_REQUIRED(mutex_);
  // True if `item` must not be written any more (cleared, or stopped
  // without waiting).
  bool Dropped(const Item& item) ABSL_LOCKS_EXCLUDED(mutex_);
  void Count(uint64_t Counts::* field) ABSL_LOCKS_EXCLUDED(mutex_);
  void Run();
  void Handle(Item& item);
#ifndef _WIN32
  // With file_mutex_ held and the folder locked.
  bool WriteRecord(int dir, const typing_log::KeyChooser::Key& key,
                   absl::string_view plain)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  void ConvertAll(int dir, const typing_log::KeyChooser::Key& key)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  bool ConvertFile(int dir, const std::string& name,
                   const typing_log::KeyChooser::Key& key)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  // Appends `plain` lines, encrypted, to `name` (a file of `key`), leaving
  // out lines that the file already holds: a conversion that stopped half
  // way may have appended them before.
  bool MoveLines(int dir, const std::string& name,
                 const typing_log::KeyChooser::Key& key,
                 const std::vector<absl::string_view>& plain)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  // nullptr if `name` exists but must not be used (link, other owner, ...).
  // Sets *missing if it does not exist.
  const FileState* State(int dir, const std::string& name, bool* missing)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  std::optional<std::string> ChooseFile(int dir,
                                        const typing_log::KeyChooser::Key& key)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
  bool Append(int dir, const std::string& name, absl::string_view records)
      ABSL_EXCLUSIVE_LOCKS_REQUIRED(file_mutex_);
#endif  // !_WIN32

  const std::string log_dir_;
  const bool can_write_;

  mutable absl::Mutex mutex_;
  std::deque<Item> queue_ ABSL_GUARDED_BY(mutex_);
  bool busy_ ABSL_GUARDED_BY(mutex_) = false;
  bool stop_ ABSL_GUARDED_BY(mutex_) = false;
  // Stopped without waiting for the thread: write nothing more.
  bool abandoned_ ABSL_GUARDED_BY(mutex_) = false;
  bool exited_ ABSL_GUARDED_BY(mutex_) = false;
  uint64_t generation_ ABSL_GUARDED_BY(mutex_) = 0;
  std::optional<std::thread> thread_ ABSL_GUARDED_BY(mutex_);
  Counts counts_ ABSL_GUARDED_BY(mutex_);

  // Writer thread only. Never used with file_mutex_ held: it may wait for
  // the keychain.
  typing_log::KeyChooser chooser_;

  // The files. Held by the writer thread while writing and by Clear().
  absl::Mutex file_mutex_;
  std::deque<uint64_t> written_ids_ ABSL_GUARDED_BY(file_mutex_);
  std::string converted_for_ ABSL_GUARDED_BY(file_mutex_);
  absl::flat_hash_map<std::string, FileState> files_
      ABSL_GUARDED_BY(file_mutex_);
};

TypingLogWriter::Core::Core(std::string log_dir,
                            std::unique_ptr<typing_log::KeyStore> store)
    : log_dir_(std::move(log_dir)),
#ifdef _WIN32
      can_write_(false),
#else   // _WIN32
      can_write_(store != nullptr && typing_log::IsAvailable()),
#endif  // _WIN32
      chooser_(std::move(store)) {
}

TypingLogWriter::Core::~Core() {
  absl::MutexLock lock(mutex_);
  WipeQueue();
}

void TypingLogWriter::Core::WipeQueue() {
  for (Item& item : queue_) {
    typing_log::Wipe(&item.line);
  }
  queue_.clear();
}

bool TypingLogWriter::Core::Push(Item item) {
  if (stop_) {
    typing_log::Wipe(&item.line);
    return false;
  }
  if (queue_.size() >= kMaxQueue) {
    ++counts_.queue_full;
    typing_log::Wipe(&item.line);
    return false;
  }
  item.generation = generation_;
  queue_.push_back(std::move(item));
  if (!thread_.has_value()) {
    // The thread keeps the core alive, also after the writer is gone.
    thread_.emplace([self = shared_from_this()] { self->Run(); });
  }
  return true;
}

bool TypingLogWriter::Core::AddEntry(uint64_t id, std::string line) {
  if (!can_write_) {
    typing_log::Wipe(&line);
    return false;
  }
  absl::MutexLock lock(mutex_);
  return Push(Item{false, id, std::move(line), 0});
}

void TypingLogWriter::Core::AddRevert(uint64_t id) {
  if (!can_write_) {
    return;
  }
  absl::MutexLock lock(mutex_);
  Push(Item{true, id, "", 0});
}

void TypingLogWriter::Core::Flush() {
  absl::MutexLock lock(mutex_);
  mutex_.Await(absl::Condition(
      +[](Core* c) ABSL_EXCLUSIVE_LOCKS_REQUIRED(c->mutex_) {
        return c->queue_.empty() && !c->busy_;
      },
      this));
}

void TypingLogWriter::Core::Stop(absl::Duration wait) {
  std::optional<std::thread> thread;
  bool finished = true;
  {
    absl::MutexLock lock(mutex_);
    stop_ = true;
    thread.swap(thread_);
    if (!thread.has_value()) {
      return;
    }
    finished = mutex_.AwaitWithTimeout(absl::Condition(&exited_), wait);
    if (!finished) {
      // Still in a keychain call (or a very slow disk): drop the rest.
      abandoned_ = true;
      counts_.stopped += queue_.size();
      WipeQueue();
    }
  }
  if (finished) {
    thread->join();
  } else {
    LOG(WARNING) << "typing log: writer did not stop in time; queued lines "
                    "dropped";
    // While the keychain hangs, every writer made and destroyed in this
    // process leaves one such thread behind until its call returns.
    thread->detach();
  }
}

TypingLogWriter::Counts TypingLogWriter::Core::counts() const {
  absl::MutexLock lock(mutex_);
  return counts_;
}

bool TypingLogWriter::Core::Dropped(const Item& item) {
  absl::MutexLock lock(mutex_);
  if (abandoned_) {
    ++counts_.stopped;
    return true;
  }
  // Queued before "clear history".
  return item.generation != generation_;
}

void TypingLogWriter::Core::Count(uint64_t Counts::* field) {
  absl::MutexLock lock(mutex_);
  ++(counts_.*field);
}

void TypingLogWriter::Core::Run() {
  while (true) {
    Item item;
    {
      absl::MutexLock lock(mutex_);
      mutex_.Await(absl::Condition(
          +[](Core* c) ABSL_EXCLUSIVE_LOCKS_REQUIRED(c->mutex_) {
            return c->stop_ || !c->queue_.empty();
          },
          this));
      if (queue_.empty()) {
        exited_ = true;  // Stopped, and everything is written.
        return;
      }
      item = std::move(queue_.front());
      queue_.pop_front();
      busy_ = true;
    }
    Handle(item);
    typing_log::Wipe(&item.line);
    absl::MutexLock lock(mutex_);
    busy_ = false;
  }
}

void TypingLogWriter::Core::Handle(Item& item) {
#ifndef _WIN32
  if (Dropped(item)) {
    return;
  }
  if (item.revert) {
    absl::MutexLock files(file_mutex_);
    if (std::find(written_ids_.begin(), written_ids_.end(), item.id) ==
        written_ids_.end()) {
      return;  // Its entry is not in the log.
    }
  }
  // Checks the switch again, through the folder that is written to. With the
  // log off, the keychain is not touched either.
  const ScopedFd dir(OpenEnabledLogDir(log_dir_));
  if (!dir.ok()) {
    Count(&Counts::not_written);
    return;
  }
  // May wait for the keychain: no lock held that Clear() or Stop() needs.
  const typing_log::KeyChooser::Key* key = chooser_.Get(Clock::GetAbslTime());
  if (key == nullptr) {
    uint64_t dropped = 0;
    {
      absl::MutexLock lock(mutex_);
      dropped = ++counts_.no_key;
    }
    if (dropped == 1 || dropped % 100 == 0) {
      LOG(WARNING) << "typing log: no key available, lines not written: "
                   << dropped;
    }
    return;
  }
  absl::MutexLock files(file_mutex_);
  // Checked again with file_mutex_ held: a Clear() from now on waits for this
  // write and then deletes it with the rest.
  if (Dropped(item)) {
    return;
  }
  // Owner-only folder, whatever the umask or earlier modes were.
  if (::fchmod(dir.get(), 0700) != 0) {
    LOG(WARNING) << "typing log: cannot use the log folder";
    Count(&Counts::not_written);
    return;
  }
  const ScopedFolderLock folder_lock(dir.get());
  if (converted_for_ != key->id) {
    ConvertAll(dir.get(), *key);
  }
  const std::string revert =
      item.revert ? absl::StrCat("{\"revert\":", item.id, "}") : "";
  if (!WriteRecord(dir.get(), *key, item.revert ? revert : item.line)) {
    Count(&Counts::not_written);
    return;
  }
  if (item.revert) {
    written_ids_.erase(
        std::find(written_ids_.begin(), written_ids_.end(), item.id));
  } else {
    written_ids_.push_back(item.id);
    if (written_ids_.size() > kMaxWrittenIds) {
      written_ids_.pop_front();
    }
  }
  Count(&Counts::written);
#endif  // !_WIN32
}

#ifndef _WIN32
const TypingLogWriter::Core::FileState* TypingLogWriter::Core::State(
    int dir, const std::string& name, bool* missing) {
  *missing = false;
  struct stat st;
  if (::fstatat(dir, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
    *missing = errno == ENOENT;
    files_.erase(name);
    return nullptr;
  }
  if (!IsUsableFile(st)) {
    files_.erase(name);
    return nullptr;
  }
  const auto it = files_.find(name);
  if (it != files_.end() && it->second.ino == st.st_ino &&
      it->second.size == st.st_size && it->second.ctime_ns == ChangeTimeNs(st)) {
    return &it->second;
  }
  std::string content;
  if (!ReadLogFile(dir, name, &content, &st, missing)) {
    files_.erase(name);
    return nullptr;
  }
  FileState state;
  state.ino = st.st_ino;
  state.size = st.st_size;
  state.ctime_ns = ChangeTimeNs(st);
  state.ends_with_newline = content.empty() || content.back() == '\n';
  for (const absl::string_view line : absl::StrSplit(content, '\n')) {
    typing_log::Record record;
    if (line.empty() || !typing_log::ParseRecord(line, &record)) {
      continue;
    }
    if (state.key_id.empty()) {
      state.key_id = record.key_id;
    }
    if (record.key_id == state.key_id) {
      state.last_seq = std::max(state.last_seq, record.seq);
    }
  }
  // Plain lines of an old file may be in it.
  typing_log::Wipe(&content);
  return &(files_[name] = std::move(state));
}

std::optional<std::string> TypingLogWriter::Core::ChooseFile(
    int dir, const typing_log::KeyChooser::Key& key) {
  const std::string month = absl::StrCat(
      kFilePrefix,
      absl::FormatTime("%Y-%m", Clock::GetAbslTime(), Clock::GetTimeZone()),
      kFileSuffix);
  for (const std::string& name : {month, KeyFileName(month, key.id)}) {
    bool missing = false;
    const FileState* state = State(dir, name, &missing);
    if (missing) {
      return name;
    }
    if (state == nullptr) {
      // A link, a FIFO, a file of someone else or with a second name: write
      // nothing.
      return std::nullopt;
    }
    if (state->key_id.empty() || state->key_id == key.id) {
      return name;
    }
  }
  return std::nullopt;
}

bool TypingLogWriter::Core::Append(int dir, const std::string& name,
                                   absl::string_view records) {
  bool missing = false;
  const FileState* state = State(dir, name, &missing);
  if (state == nullptr && !missing) {
    return false;
  }
  FileState next = missing ? FileState{} : *state;
  // A line cut short (power loss in the middle of an append) must not take
  // the next record with it.
  const bool needs_newline = !missing && !state->ends_with_newline;
  const ScopedFd file(::openat(
      dir, name.c_str(),
      O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC,
      0600));
  struct stat st;
  if (!file.ok() || ::fstat(file.get(), &st) != 0 || !IsUsableFile(st) ||
      ::fchmod(file.get(), 0600) != 0) {
    LOG(WARNING) << "typing log: cannot use the log file";
    files_.erase(name);
    return false;
  }
  const std::string data =
      needs_newline ? absl::StrCat("\n", records) : std::string(records);
  if (!WriteAll(file.get(), data) || ::fstat(file.get(), &st) != 0) {
    LOG(WARNING) << "typing log: write failed";
    files_.erase(name);
    return false;
  }
  for (const absl::string_view line :
       absl::StrSplit(records, '\n', absl::SkipEmpty())) {
    typing_log::Record record;
    if (!typing_log::ParseRecord(line, &record)) {
      continue;
    }
    if (next.key_id.empty()) {
      next.key_id = record.key_id;
    }
    if (record.key_id == next.key_id) {
      next.last_seq = std::max(next.last_seq, record.seq);
    }
  }
  next.ino = st.st_ino;
  next.size = st.st_size;
  next.ctime_ns = ChangeTimeNs(st);
  next.ends_with_newline = true;
  files_[name] = std::move(next);
  return true;
}

bool TypingLogWriter::Core::WriteRecord(int dir,
                                        const typing_log::KeyChooser::Key& key,
                                        absl::string_view plain) {
  const std::optional<std::string> name = ChooseFile(dir, key);
  if (!name.has_value()) {
    return false;
  }
  bool missing = false;
  const FileState* state = State(dir, *name, &missing);
  if (state == nullptr && !missing) {
    return false;
  }
  const uint64_t seq =
      (missing || state->key_id != key.id) ? 1 : state->last_seq + 1;
  std::string record;
  if (!typing_log::EncryptLine(key.key, plain, seq, &record)) {
    return false;
  }
  return Append(dir, *name, absl::StrCat(record, "\n"));
}

void TypingLogWriter::Core::ConvertAll(int dir,
                                       const typing_log::KeyChooser::Key& key) {
  bool done = true;
  for (const std::string& name : ListNames(dir)) {
    if (IsTempFileName(name)) {
      // Left by a conversion that stopped half way; holds encrypted lines
      // only, and its file still has all of its lines.
      struct stat st;
      if (::fstatat(dir, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) == 0 &&
          S_ISREG(st.st_mode) && st.st_uid == ::geteuid()) {
        ::unlinkat(dir, name.c_str(), 0);
      }
    } else if (IsLogFileName(name) && !ConvertFile(dir, name, key)) {
      done = false;
    }
  }
  if (done) {
    converted_for_ = key.id;
  }
}

bool TypingLogWriter::Core::MoveLines(
    int dir, const std::string& name, const typing_log::KeyChooser::Key& key,
    const std::vector<absl::string_view>& plain) {
  bool missing = false;
  const FileState* state = State(dir, name, &missing);
  if (state == nullptr && !missing) {
    return false;
  }
  if (!missing && !state->key_id.empty() && state->key_id != key.id) {
    return false;  // Never mix keys in one file.
  }
  uint64_t seq = missing ? 0 : state->last_seq;
  // What the file already holds, decrypted, sorted, each usable once.
  std::vector<std::string> present;
  if (!missing) {
    std::string content;
    struct stat st;
    bool gone = false;
    if (!ReadLogFile(dir, name, &content, &st, &gone)) {
      return false;
    }
    for (const absl::string_view line : absl::StrSplit(content, '\n')) {
      std::string text;
      if (!line.empty() &&
          typing_log::DecryptLine(key.key, line, &text) ==
              typing_log::DecryptResult::kOk) {
        present.push_back(std::move(text));
      }
    }
    std::sort(present.begin(), present.end());
  }
  std::vector<bool> used(present.size(), false);
  std::string records;
  bool ok = true;
  for (const absl::string_view line : plain) {
    auto it = std::lower_bound(present.begin(), present.end(), line);
    while (it != present.end() && *it == line && used[it - present.begin()]) {
      ++it;
    }
    if (it != present.end() && *it == line) {
      used[it - present.begin()] = true;
      continue;  // Moved by an earlier try.
    }
    std::string record;
    if (!typing_log::EncryptLine(key.key, line, ++seq, &record)) {
      ok = false;
      break;
    }
    absl::StrAppend(&records, record, "\n");
  }
  for (std::string& text : present) {
    typing_log::Wipe(&text);
  }
  if (!ok) {
    return false;
  }
  return records.empty() || Append(dir, name, records);
}

bool TypingLogWriter::Core::ConvertFile(
    int dir, const std::string& name, const typing_log::KeyChooser::Key& key) {
  std::string content;
  struct stat st;
  bool missing = false;
  if (!ReadLogFile(dir, name, &content, &st, &missing)) {
    // Gone, or not a file the logger may touch (link, other owner, ...).
    return true;
  }
  const std::vector<absl::string_view> lines =
      absl::StrSplit(content, '\n', absl::SkipEmpty());
  std::string file_key;
  std::vector<absl::string_view> plain_lines;
  for (const absl::string_view line : lines) {
    typing_log::Record record;
    if (typing_log::ParseRecord(line, &record)) {
      if (file_key.empty()) {
        file_key = record.key_id;
      }
    } else if (!typing_log::LooksLikeRecord(line)) {
      // Everything that is not a record is treated as plain text, damaged
      // lines too, since they may hold typed text. A record with a number out
      // of range holds no plain text and is kept as it is.
      plain_lines.push_back(line);
    }
  }
  bool ok = true;
  if (plain_lines.empty()) {
    // Nothing to do.
  } else if (file_key.empty() || file_key == key.id) {
    // The whole file again, in its order, numbered from 1: the records of
    // this key decrypted and encrypted again, the plain lines encrypted. One
    // rename, so a second try after a crash starts from the same file.
    std::string kept;
    uint64_t seq = 0;
    for (const absl::string_view line : lines) {
      typing_log::Record record;
      std::string text;
      std::string encrypted;
      if (typing_log::ParseRecord(line, &record)) {
        if (record.key_id != key.id ||
            typing_log::DecryptRecord(key.key, record, &text) !=
                typing_log::DecryptResult::kOk) {
          // Of another key, or damaged: kept as it is.
          absl::StrAppend(&kept, line, "\n");
          continue;
        }
        ok = typing_log::EncryptLine(key.key, text, ++seq, &encrypted);
        typing_log::Wipe(&text);
      } else if (typing_log::LooksLikeRecord(line)) {
        // A record whose number is out of range: kept as it is.
        absl::StrAppend(&kept, line, "\n");
        continue;
      } else {
        ok = typing_log::EncryptLine(key.key, line, ++seq, &encrypted);
      }
      if (!ok) {
        break;
      }
      absl::StrAppend(&kept, encrypted, "\n");
    }
    files_.erase(name);
    ok = ok && ReplaceFile(dir, name, kept);
  } else {
    // A file with records of another key keeps only those; its plain lines go
    // to this key's file of the same month. If the process stops between the
    // two steps, the next try finds the lines already moved and does not add
    // them again.
    std::string kept;
    for (const absl::string_view line : lines) {
      if (typing_log::LooksLikeRecord(line)) {
        absl::StrAppend(&kept, line, "\n");
      }
    }
    ok = MoveLines(dir, KeyFileName(name, key.id), key, plain_lines);
    files_.erase(name);
    ok = ok && ReplaceFile(dir, name, kept);
  }
  const size_t converted = plain_lines.size();
  plain_lines.clear();
  typing_log::Wipe(&content);
  if (!ok) {
    LOG(WARNING) << "typing log: cannot convert an old log file";
    return false;
  }
  if (converted > 0) {
    absl::MutexLock lock(mutex_);
    counts_.converted += converted;
  }
  return true;
}
#endif  // !_WIN32

void TypingLogWriter::Core::Clear() {
  {
    absl::MutexLock lock(mutex_);
    WipeQueue();
    ++generation_;
  }
  // Only file work holds this lock, never a keychain call.
  absl::MutexLock files(file_mutex_);
  written_ids_.clear();
  files_.clear();
  converted_for_.clear();

#ifdef _WIN32
  // Collect first: removing files while reading a folder can skip entries.
  std::vector<std::filesystem::path> logs;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(log_dir_, ec), end;
       !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if ((IsLogFileName(name) || IsTempFileName(name)) &&
        it->is_regular_file(ec)) {
      logs.push_back(it->path());
    }
  }
  for (const std::filesystem::path& log : logs) {
    std::error_code remove_error;
    if (!std::filesystem::remove(log, remove_error)) {
      LOG(ERROR) << "typing log: cannot delete a log file: "
                 << remove_error.message();
    }
  }
#else   // _WIN32
  // Same checks as for writing: a linked folder or one of another user is not
  // read, so nothing outside the profile is deleted.
  const ScopedFd dir(OpenLogDir(log_dir_));
  if (!dir.ok()) {
    return;
  }
  const ScopedFolderLock folder_lock(dir.get());
  for (const std::string& name : ListNames(dir.get())) {
    if (!IsLogFileName(name) && !IsTempFileName(name)) {
      continue;
    }
    struct stat st;
    // Only regular files: links and folders with a log name stay.
    if (::fstatat(dir.get(), name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0 ||
        !S_ISREG(st.st_mode)) {
      continue;
    }
    if (::unlinkat(dir.get(), name.c_str(), 0) != 0) {
      LOG(ERROR) << "typing log: cannot delete a log file, errno " << errno;
    }
  }
#endif  // _WIN32
}

TypingLogWriter::TypingLogWriter(std::string log_dir,
                                 std::unique_ptr<typing_log::KeyStore> store)
    : core_(std::make_shared<Core>(std::move(log_dir), std::move(store))) {
  Registry& registry = GetRegistry();
  absl::MutexLock lock(registry.mutex);
  registry.writers.insert(this);
}

TypingLogWriter::~TypingLogWriter() {
  {
    Registry& registry = GetRegistry();
    absl::MutexLock lock(registry.mutex);
    registry.writers.erase(this);
  }
  core_->Stop(kStopWait);
}

bool TypingLogWriter::IsEnabled(const std::string& log_dir) {
#ifdef _WIN32
  return false;
#else   // _WIN32
  const ScopedFd dir(OpenEnabledLogDir(log_dir));
  return dir.ok();
#endif  // _WIN32
}

bool TypingLogWriter::AddEntry(uint64_t id, std::string line) {
  return core_->AddEntry(id, std::move(line));
}

void TypingLogWriter::AddRevert(uint64_t id) { core_->AddRevert(id); }

void TypingLogWriter::Clear() { core_->Clear(); }

void TypingLogWriter::Flush() { core_->Flush(); }

void TypingLogWriter::FlushAllForTesting() {
  Registry& registry = GetRegistry();
  absl::MutexLock lock(registry.mutex);
  for (TypingLogWriter* writer : registry.writers) {
    writer->Flush();
  }
}

TypingLogWriter::Counts TypingLogWriter::counts() const {
  return core_->counts();
}

}  // namespace mozc
