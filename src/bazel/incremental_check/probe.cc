// Copyright 2026 Oshiruko contributors
// SPDX-License-Identifier: BSD-3-Clause

// Prints the values of a source header and of a generated include file.
// See tools/check_incremental_build.sh.

#include <cstdio>

#include "bazel/incremental_check/header_value.h"

constexpr int kGeneratedValue =
#include "bazel/incremental_check/generated_value.inc"
    ;

int main() {
  std::printf("header=%d generated=%d\n", kHeaderValue, kGeneratedValue);
  return 0;
}
