#include "session/zenz_client_factory.h"

#include <chrono>
#include <memory>
#include <mutex>
#include <string>

#if defined(__APPLE__)
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#include <limits.h>
#include <mach-o/dyld.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>

#include <cerrno>
#include <system_error>
#include <thread>

#include "absl/log/log.h"
#include "absl/strings/match.h"
#include "absl/strings/string_view.h"
#include "base/file_util.h"
#include "base/process.h"
#include "base/system_util.h"
#endif  // TARGET_OS_OSX
#endif  // __APPLE__

#if defined(__linux__) && !defined(__ANDROID__)
#include <utility>

#include "absl/time/time.h"
#include "base/file_util.h"
#include "base/system_util.h"
#include "session/zenz_linux_scorer_launch_manager.h"
#endif  // __linux__ && !__ANDROID__

#include "session/zenz_live_corrector.h"
#include "session/zenz_named_pipe_client.h"
#include "session/zenz_unix_socket_client.h"
#include "zenz/zenz_unix_socket_path.h"

namespace mozc {
namespace session {

#if defined(__APPLE__) && TARGET_OS_OSX
// Testable implementation shared by the production scorer launcher and the
// macOS regression test. Do not alter child ownership or SIGCHLD handling.
namespace internal {
// MozcConverter is the scorer's parent and lives for the whole login session.
// The scorer can exit on its own (startup failure, losing the singleton lock
// to an already running scorer, or a crash), so it must be reaped here or it
// lingers as a zombie child of the converter.
void ReapScorerAsync(pid_t pid) {
  try {
    std::thread([pid] {
      int status = 0;
      while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
      }
    }).detach();
  } catch (const std::system_error& e) {
    LOG(ERROR) << "Failed to start the Zenz scorer reaper: " << e.what();
  }
}

bool IsInsideDirectory(absl::string_view path, absl::string_view directory) {
  while (directory.size() > 1 && directory.back() == '/') {
    directory.remove_suffix(1);
  }
  if (directory.empty() || !absl::StartsWith(path, directory)) {
    return false;
  }
  return path.size() == directory.size() || path[directory.size()] == '/';
}

}  // namespace internal
#endif  // __APPLE__ && TARGET_OS_OSX

namespace {

#if defined(__APPLE__) && TARGET_OS_OSX

constexpr char kZenzRuntimeDirectory[] = "ZenzRuntime";
constexpr char kZenzScorerExecutable[] = "mozc_zenz_scorer";
constexpr auto kScorerLaunchThrottle = std::chrono::seconds(2);

struct ScorerLaunchState {
  std::mutex mutex;
  std::chrono::steady_clock::time_point last_launch;
  bool has_launched = false;
};

bool LaunchMacScorer(ScorerLaunchState& state, absl::string_view argument) {
  // MozcConverter is normally a singleton, but several Zenz worker requests
  // can observe the same cold start. Serialize the short spawn operation and
  // treat a recent successful launch as one already in progress.
  const std::lock_guard<std::mutex> lock(state.mutex);
  const auto now = std::chrono::steady_clock::now();
  if (state.has_launched && now - state.last_launch < kScorerLaunchThrottle) {
    return true;
  }

  const std::string scorer_path = FileUtil::JoinPath({
      SystemUtil::GetServerDirectory(),
      kZenzRuntimeDirectory,
      kZenzScorerExecutable,
  });

  size_t pid = 0;
  // The converter may concurrently create IPC descriptors and set CLOEXEC
  // afterwards. Do not let the scorer inherit those transient descriptors.
  if (!Process::SpawnProcessWithFileDescriptorPolicy(
          scorer_path, argument, &pid,
          Process::FileDescriptorPolicy::kStandardStreamsOnly)) {
    LOG(ERROR) << "Failed to launch the bundled Zenz scorer";
    return false;
  }
  if (pid > 0) {
    internal::ReapScorerAsync(static_cast<pid_t>(pid));
  }

  state.has_launched = true;
  state.last_launch = now;
  return true;
}

bool LaunchMacZenzScorer() {
  static ScorerLaunchState* const state = new ScorerLaunchState();
  return LaunchMacScorer(*state, "");
}

constexpr char kEnglishNextWordFlag[] = "--english-next-word";
constexpr char kEnglishModelFile[] = "smollm2-135m-Q8_0.gguf";

// Whether this process is the installed converter, under the app's server
// directory. Tests and tools built elsewhere must never connect to the
// installed English scorer's socket or start it.
bool IsInstalledServerProcess() {
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string executable(size, '\0');
  if (size == 0 || _NSGetExecutablePath(executable.data(), &size) != 0) {
    return false;
  }
  char resolved_executable[PATH_MAX];
  char resolved_directory[PATH_MAX];
  const std::string directory = SystemUtil::GetServerDirectory();
  if (::realpath(executable.c_str(), resolved_executable) == nullptr ||
      ::realpath(directory.c_str(), resolved_directory) == nullptr) {
    return false;
  }
  return internal::IsInsideDirectory(resolved_executable, resolved_directory);
}

bool LaunchMacEnglishNextWordScorer() {
  // A build without the model must not start a scorer that cannot load it.
  if (!FileUtil::FileExists(FileUtil::JoinPath({
                                SystemUtil::GetServerDirectory(),
                                kZenzRuntimeDirectory, "models",
                                kEnglishModelFile,
                            }))
           .ok()) {
    return false;
  }
  static ScorerLaunchState* const state = new ScorerLaunchState();
  return LaunchMacScorer(*state, kEnglishNextWordFlag);
}

#endif  // __APPLE__ && TARGET_OS_OSX

#if defined(__linux__) && !defined(__ANDROID__)

constexpr char kLinuxZenzRuntimeDirectory[] = "ZenzRuntime";
constexpr char kLinuxScorerLauncher[] = "mozc_zenz_launcher";

// Both the product factory and the isolated test seam use the identical
// transport/launcher callback. The sole production difference is that its
// manager is process-shared, rather than scoped to an isolated test client.
std::unique_ptr<ZenzClient> MakeLinuxZenzClient(
    std::string socket_path,
    std::shared_ptr<ZenzLinuxScorerLaunchManager> manager) {
  return std::make_unique<ZenzUnixSocketClient>(
      std::move(socket_path),
      [manager = std::move(manager)](
          const ZenzUnixSocketClient::CancelCheck& is_cancelled) {
        return manager->RequestLaunch(is_cancelled);
      },
      absl::Seconds(15));
}

#endif  // __linux__ && !__ANDROID__

}  // namespace

#if defined(__linux__) && !defined(__ANDROID__)
namespace internal {

std::unique_ptr<ZenzClient> CreateLinuxZenzClientForTest(
    std::string socket_path, std::string launcher_path) {
  // This seam is used only by explicit, private-runtime tests. Production
  // CreateZenzClient never reads a user-supplied executable override.
  return MakeLinuxZenzClient(
      std::move(socket_path),
      std::make_shared<ZenzLinuxScorerLaunchManager>(
          std::move(launcher_path)));
}

}  // namespace internal
#endif  // __linux__ && !__ANDROID__

std::unique_ptr<ZenzClient> CreateZenzClient() {
#if defined(__APPLE__) && TARGET_OS_OSX
  return std::make_unique<ZenzUnixSocketClient>(
      ::mozc::zenz::GetZenzUnixSocketPath(), &LaunchMacZenzScorer);
#elif defined(__linux__) && !defined(__ANDROID__)
  const std::string socket_path = ::mozc::zenz::GetZenzUnixSocketPath();
  if (socket_path.empty()) {
    // Invalid XDG_RUNTIME_DIR: fail closed without constructing a manager.
    return std::make_unique<ZenzUnixSocketClient>(socket_path);
  }
  // This fixed product path comes from config.bzl (currently /usr/lib/mozkey).
  // It cannot be overridden by XDG_RUNTIME_DIR or arbitrary environment vars.
  // An absent ZenzRuntime fails closed inside the manager, without spawning.
  static const std::shared_ptr<ZenzLinuxScorerLaunchManager> manager =
      std::make_shared<ZenzLinuxScorerLaunchManager>(FileUtil::JoinPath({
          SystemUtil::GetServerDirectory(), kLinuxZenzRuntimeDirectory,
          kLinuxScorerLauncher,
      }));
  return MakeLinuxZenzClient(socket_path, manager);
#else
  return std::make_unique<ZenzNamedPipeClient>();
#endif  // __APPLE__ && TARGET_OS_OSX
}

std::unique_ptr<ZenzClient> CreateEnglishNextWordClient() {
#if defined(__APPLE__) && TARGET_OS_OSX
  static const bool installed = IsInstalledServerProcess();
  if (!installed) {
    // Not the installed converter (a test or a development build): a client
    // that is never available, so nothing connects or launches.
    return std::make_unique<ZenzUnixSocketClient>(std::string());
  }
  return std::make_unique<ZenzUnixSocketClient>(
      ::mozc::zenz::GetEnglishNextWordUnixSocketPath(),
      &LaunchMacEnglishNextWordScorer);
#else
  // English mode exists on macOS only.
  return std::make_unique<ZenzUnixSocketClient>(std::string());
#endif  // __APPLE__ && TARGET_OS_OSX
}

}  // namespace session
}  // namespace mozc
