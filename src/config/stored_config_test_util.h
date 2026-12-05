// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

#ifndef MOZC_CONFIG_STORED_CONFIG_TEST_UTIL_H_
#define MOZC_CONFIG_STORED_CONFIG_TEST_UTIL_H_

#include <string>
#include <vector>

#include "protocol/config.pb.h"

namespace mozc {
namespace config {

// Names of the fields that were added, removed or changed between two stored
// (unnormalized) configs, by field number. Unknown fields that differ are
// reported as "<unknown fields>".
std::vector<std::string> ChangedStoredFields(const Config &before,
                                             const Config &after);

// Writes `config` as the raw config file, bypassing normalization, and
// reloads it. Returns false if the file cannot be written.
bool WriteRawConfigFile(const Config &config);

// Reads the raw config file without normalization.
bool ReadRawConfigFile(Config *config);

}  // namespace config
}  // namespace mozc

#endif  // MOZC_CONFIG_STORED_CONFIG_TEST_UTIL_H_
