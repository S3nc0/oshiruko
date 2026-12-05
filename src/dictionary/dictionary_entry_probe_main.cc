// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Reports which entries of a Mozc dictionary text file are in the system
// dictionary of a built data set. The data set is read from a file
// (--data_file) or found inside a binary that embeds it (--binary, for
// example MozcConverter from a package). Nothing else is read or written:
// no user profile, no user dictionary.
//
// Entries are lines of "reading<TAB>lid<TAB>rid<TAB>cost<TAB>surface"; an
// entry is found when the system dictionary has a token with that reading
// and surface.
//
// Output: "checked=N found=M" and up to --show found entries. With
// --expect_none the exit code is 1 when any entry is found.

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "absl/flags/flag.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "base/file_stream.h"
#include "base/file_util.h"
#include "base/init_mozc.h"
#include "data_manager/data_manager.h"
#include "dictionary/dictionary_interface.h"
#include "dictionary/dictionary_token.h"
#include "dictionary/system/system_dictionary.h"

ABSL_FLAG(std::string, data_file, "", "Mozc data set file");
ABSL_FLAG(std::string, binary, "",
          "Binary that embeds a Mozc data set, such as MozcConverter");
ABSL_FLAG(std::string, entries, "", "Dictionary text file with the entries");
ABSL_FLAG(int32_t, show, 10, "How many found entries to print");
ABSL_FLAG(bool, expect_none, false, "Exit with 1 if any entry is found");

namespace mozc {
namespace {

constexpr absl::string_view kMagic("\xEFMOZC\r\n", 7);
// Magic, at least one byte of content and the 24-byte footer of a data set.
constexpr size_t kMinDataSetSize = 7 + 1 + 24;

uint64_t ReadBigEndian64(absl::string_view bytes, size_t pos) {
  uint64_t value = 0;
  for (size_t i = 0; i < 8; ++i) {
    value = (value << 8) | static_cast<unsigned char>(bytes[pos + i]);
  }
  return value;
}

// A data set starts with the magic and ends with its own size (big endian).
// Returns the first such block that DataManager accepts.
std::optional<absl::string_view> FindDataSet(absl::string_view bytes) {
  for (size_t start = bytes.find(kMagic); start != absl::string_view::npos;
       start = bytes.find(kMagic, start + 1)) {
    for (size_t end = start + kMinDataSetSize; end <= bytes.size(); ++end) {
      if (ReadBigEndian64(bytes, end - 8) != end - start) {
        continue;
      }
      const absl::string_view candidate = bytes.substr(start, end - start);
      if (DataManager::CreateFromArray(candidate, kMagic).ok()) {
        return candidate;
      }
    }
  }
  return std::nullopt;
}

class SurfaceCollector : public dictionary::DictionaryInterface::Callback {
 public:
  ResultType OnToken(absl::string_view key, absl::string_view actual_key,
                     dictionary::Token token) override {
    surfaces.push_back(token.value);
    return TRAVERSE_CONTINUE;
  }
  std::vector<std::string> surfaces;
};

int Run() {
  std::string bytes;
  if (!absl::GetFlag(FLAGS_data_file).empty()) {
    absl::StatusOr<std::string> read =
        FileUtil::GetContents(absl::GetFlag(FLAGS_data_file));
    if (!read.ok()) {
      std::cerr << "Cannot read --data_file: " << read.status() << "\n";
      return 2;
    }
    bytes = *std::move(read);
  } else if (!absl::GetFlag(FLAGS_binary).empty()) {
    absl::StatusOr<std::string> read =
        FileUtil::GetContents(absl::GetFlag(FLAGS_binary));
    if (!read.ok()) {
      std::cerr << "Cannot read --binary: " << read.status() << "\n";
      return 2;
    }
    bytes = *std::move(read);
  } else {
    std::cerr << "Give --data_file or --binary.\n";
    return 2;
  }
  const std::optional<absl::string_view> data =
      absl::GetFlag(FLAGS_binary).empty()
          ? std::optional<absl::string_view>(bytes)
          : FindDataSet(bytes);
  if (!data.has_value()) {
    std::cerr << "No Mozc data set found in the binary.\n";
    return 2;
  }
  DataManager::DMStatusOr manager = DataManager::CreateFromArray(*data, kMagic);
  if (!manager.ok()) {
    std::cerr << "Not a Mozc data set: " << manager.status() << "\n";
    return 2;
  }
  const absl::string_view dictionary_data =
      (*manager)->GetSystemDictionaryData();
  absl::StatusOr<std::unique_ptr<dictionary::SystemDictionary>> system =
      dictionary::SystemDictionary::Builder(
          dictionary_data.data(), static_cast<int>(dictionary_data.size()))
          .Build();
  if (!system.ok()) {
    std::cerr << "Cannot open the system dictionary: " << system.status()
              << "\n";
    return 2;
  }

  InputFileStream entries(absl::GetFlag(FLAGS_entries));
  if (!entries) {
    std::cerr << "Cannot read --entries.\n";
    return 2;
  }
  size_t checked = 0;
  size_t found = 0;
  std::string line;
  while (std::getline(entries, line)) {
    const std::vector<absl::string_view> fields =
        absl::StrSplit(line, '\t');
    if (fields.size() < 5 || fields[0].empty() || fields[4].empty()) {
      continue;
    }
    ++checked;
    SurfaceCollector collector;
    (*system)->LookupExact(fields[0], &collector);
    for (const std::string& surface : collector.surfaces) {
      if (surface == fields[4]) {
        if (found < static_cast<size_t>(absl::GetFlag(FLAGS_show))) {
          std::cout << "found\t" << fields[0] << "\t" << fields[4] << "\n";
        }
        ++found;
        break;
      }
    }
  }
  std::cout << "data_set_bytes=" << data->size() << " checked=" << checked
            << " found=" << found << std::endl;
  if (checked == 0) {
    std::cerr << "No entries were read from --entries.\n";
    return 2;
  }
  return absl::GetFlag(FLAGS_expect_none) && found > 0 ? 1 : 0;
}

}  // namespace
}  // namespace mozc

int main(int argc, char** argv) {
  mozc::InitMozc(argv[0], &argc, &argv);
  return mozc::Run();
}
