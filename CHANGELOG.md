# Changelog

Changes in the Oshiruko fork, newest first. The format is based on
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/). Mozkey's own release
notes are in [its README](docs/upstream/README.mozkey.md).

## [Unreleased]

### Changed

- 2026-12-03: Show the product as Oshiruko (お汁粉) with its own icon. Bundle IDs, install paths and the profile folder stay as they were ([#2](https://github.com/S3nc0/oshiruko/pull/2)).

### Added

- 2026-12-03: Scripts in `tools/ai/` that build training pairs and score the conversion models on local test sets, with a [guide](docs/ai_data_and_scoring.md) ([#4](https://github.com/S3nc0/oshiruko/pull/4)).
- 2026-12-03: One regression command, `tools/run_regression.sh`, with input-flow tests and a baseline ([#3](https://github.com/S3nc0/oshiruko/pull/3)).
- 2026-12-03: READMEs in English and Japanese, the logo and this changelog. Mozkey's README moved to `docs/upstream/` ([#2](https://github.com/S3nc0/oshiruko/pull/2)).
- 2026-12-03: Build setup for Apple Silicon ([#1](https://github.com/S3nc0/oshiruko/pull/1)).
