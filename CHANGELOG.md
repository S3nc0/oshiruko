# Changelog

Changes in the Oshiruko fork, newest first. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Mozkey's own release
notes are in [its README](docs/upstream/README.mozkey.md).

## [Unreleased]

### Changed

- 2026-12-04: Add the candidate window look to the Appearance page of the settings: theme, five base colours, corner radius, opacity, switches for the usage panel and the AI label, and a live preview. Settings apply without a restart, and settings you did not touch are kept. The Japanese label for opacity is now 不透明度. See [the appearance guide](docs/oshiruko_appearance.md) ([#10](https://github.com/S3nc0/oshiruko/pull/10)).
- 2026-12-03: Rewrite the Japanese README from the English one ([#6](https://github.com/S3nc0/oshiruko/pull/6)).
- 2026-12-03: Draw the candidate window, usage panel and status indicator in a Material 3 scheme, light and dark, with a green default. The new settings have no settings page yet; see [the appearance guide](docs/oshiruko_appearance.md) ([#5](https://github.com/S3nc0/oshiruko/pull/5)).
- 2026-12-03: Show the product as Oshiruko (お汁粉) with its own icon. Bundle IDs, install paths and the profile folder stay as they were ([#2](https://github.com/S3nc0/oshiruko/pull/2)).

### Fixed

- 2026-12-04: Recompile C++ code when only a header or a generated file changed. Incremental builds on macOS kept old objects, so a package could carry an old dictionary. `tools/check_incremental_build.sh` checks this in the regression run and before packaging; see [the build guide](docs/build_oshiruko_macos.md#stale-objects) ([#8](https://github.com/S3nc0/oshiruko/pull/8)).

### Added

- 2026-12-03: Optional Wikipedia and NEologd dictionary, with pinned downloads, ranked low so common conversions stay the same, and a guide to the dictionaries and word lists ([#7](https://github.com/S3nc0/oshiruko/pull/7)).
- 2026-12-04: Opt-in typing logger that saves confirmed conversions to a local, owner-only file, with a [guide](docs/typing_logger.md) ([#9](https://github.com/S3nc0/oshiruko/pull/9)).
- 2026-12-03: Scripts in `tools/ai/` that build training pairs and score the conversion models on local test sets, with a [guide](docs/ai_data_and_scoring.md) ([#4](https://github.com/S3nc0/oshiruko/pull/4)).
- 2026-12-03: One regression command, `tools/run_regression.sh`, with input-flow tests and a baseline ([#3](https://github.com/S3nc0/oshiruko/pull/3)).
- 2026-12-03: READMEs in English and Japanese, the logo and this changelog. Mozkey's README moved to `docs/upstream/` ([#2](https://github.com/S3nc0/oshiruko/pull/2)).
- 2026-12-03: Build setup for Apple Silicon ([#1](https://github.com/S3nc0/oshiruko/pull/1)).
