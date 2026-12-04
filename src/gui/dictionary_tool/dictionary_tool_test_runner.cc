// Copyright 2026, Oshiruko contributors.
// SPDX-License-Identifier: BSD-3-Clause

// Runs the DictionaryTool / FindDialog Qt test bundle inside a private temp
// HOME and CFFIXED_USER_HOME so the owner's profile is never touched.

#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

bool Exists(const std::string& path) {
  struct stat st;
  return stat(path.c_str(), &st) == 0;
}

std::string Env(const char* name) {
  const char* value = getenv(name);
  return value == nullptr ? std::string() : std::string(value);
}

}  // namespace

int main(int argc, char** argv) {
  const std::string srcdir = Env("TEST_SRCDIR");
  const std::string tmpdir = Env("TEST_TMPDIR");
  if (srcdir.empty() || tmpdir.empty()) {
    fprintf(stderr, "Run this test with bazel test.\n");
    return 1;
  }
  std::string zip;
  for (const char* repo : {"_main", "mozc"}) {
    const std::string candidate =
        srcdir + "/" + repo +
        "/gui/dictionary_tool/dictionary_tool_test_macos.zip";
    if (Exists(candidate)) {
      zip = candidate;
      break;
    }
  }
  if (zip.empty()) {
    fprintf(stderr, "The test bundle is missing from the runfiles.\n");
    return 1;
  }
  const std::string bundle_dir = tmpdir + "/bundle";
  const std::string home = tmpdir + "/home";
  if (system(("mkdir -p '" + bundle_dir + "' '" + home +
              "' && /usr/bin/unzip -q -o '" + zip + "' -d '" + bundle_dir + "'")
                 .c_str()) != 0) {
    fprintf(stderr, "Could not unpack the test bundle.\n");
    return 1;
  }
  setenv("HOME", home.c_str(), 1);
  setenv("CFFIXED_USER_HOME", home.c_str(), 1);

  const std::string app =
      bundle_dir +
      "/DictionaryToolTest.app/Contents/MacOS/DictionaryToolTest";
  std::vector<std::string> args = {app};
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);
  const std::string xml = Env("XML_OUTPUT_FILE");
  if (!xml.empty()) args.push_back("--gtest_output=xml:" + xml);
  std::vector<char*> raw;
  for (std::string& arg : args) raw.push_back(arg.data());
  raw.push_back(nullptr);
  execv(app.c_str(), raw.data());
  perror("execv");
  return 1;
}
