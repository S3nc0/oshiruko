// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#include "config/stored_config_test_util.h"

#include <algorithm>
#include <istream>
#include <memory>
#include <string>
#include <vector>

#include "base/config_file_stream.h"
#include "config/config_handler.h"
#include "protocol/config.pb.h"

namespace mozc {
namespace config {

std::vector<std::string> ChangedStoredFields(const Config &before,
                                             const Config &after) {
  const auto *reflection = Config::GetReflection();
  std::vector<const google::protobuf::FieldDescriptor *> fields;
  reflection->ListFields(before, &fields);
  std::vector<const google::protobuf::FieldDescriptor *> after_fields;
  reflection->ListFields(after, &after_fields);
  fields.insert(fields.end(), after_fields.begin(), after_fields.end());
  std::sort(fields.begin(), fields.end(), [](const auto *a, const auto *b) {
    return a->number() < b->number();
  });
  fields.erase(std::unique(fields.begin(), fields.end()), fields.end());

  Config rest_before = before;
  Config rest_after = after;
  std::vector<std::string> changed;
  for (const auto *field : fields) {
    Config one_before, one_after;
    reflection->SwapFields(&rest_before, &one_before, {field});
    reflection->SwapFields(&rest_after, &one_after, {field});
    if (one_before.SerializeAsString() != one_after.SerializeAsString()) {
      changed.push_back(std::string(field->name()));
    }
  }
  // Only unknown fields are left.
  if (rest_before.SerializeAsString() != rest_after.SerializeAsString()) {
    changed.push_back("<unknown fields>");
  }
  return changed;
}

bool WriteRawConfigFile(const Config &config) {
  if (!ConfigFileStream::AtomicUpdate(
          ConfigHandler::GetConfigFileNameForTesting(),
          config.SerializeAsString())) {
    return false;
  }
  ConfigHandler::Reload();
  return true;
}

bool ReadRawConfigFile(Config *config) {
  std::unique_ptr<std::istream> is(ConfigFileStream::OpenReadBinary(
      ConfigHandler::GetConfigFileNameForTesting()));
  return is != nullptr && config->ParseFromIstream(is.get());
}

}  // namespace config
}  // namespace mozc
