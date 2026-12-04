# Third-party notices

This product includes third-party software and model files.

## Zenz v3.2 small GGUF

- Repository: Miwa-Keita/zenz-v3.2-small-gguf
- Source: Hugging Face
- Original model file: ggml-model-Q5_K_M.gguf
- Included file: models/zenz-v3.2-small-Q5_K_M.gguf
- License: Apache License 2.0
- Source repository URL: https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf
- Source file URL: https://huggingface.co/Miwa-Keita/zenz-v3.2-small-gguf/blob/main/ggml-model-Q5_K_M.gguf
- Source commit observed for the model upload: c67e03e
- Notes: Distributed without modification except for file placement, file naming, and packaging into the macOS PKG installer.

## SmolLM2-135M (English next-word suggestions)

- Repository: HuggingFaceTB/SmolLM2-135M
- Source: Hugging Face
- Source repository URL: https://huggingface.co/HuggingFaceTB/SmolLM2-135M
- Source revision: 93efa2f097d58c2a74874c7e644dbc9b0cee75a2
- Original model file: model.safetensors (SHA-256 80521b40281d6ce74e35c9282c22539e75aa0ac8578892b2a59955ef78d55da1)
- Included file: models/smollm2-135m-Q8_0.gguf (SHA-256 698cd0168a9b28c2b899215a9184d1d4d993e90a4157ae488ac3cc514d3df5f9)
- License: Apache License 2.0
- Notes: Converted to GGUF with llama.cpp v0.7.0 and quantized to Q8_0 with the same version; no other change.

## English word list (optional, English mode)

- Project: SymSpell, https://github.com/wolfgarbe/SymSpell (MIT License)
- Source revision: 6b8efd7d5053b68013e0193357a79011aa648ce2
- Included file: English/frequency_dictionary_en_82_765.txt (SHA-256 c604e1121e398ae7c7fbf777f11e0a0f2fa66eda932cb9fba1321466cf3acd7b), present only if the build included it
- Derived from: Google Books Ngram data (CC BY 3.0) and SCOWL by Kevin Atkinson
- Notices: licenses/english-word-list.txt (SymSpell MIT text, Ngram attribution, SCOWL Copyright file)
- Notes: Copied without change.

## llama.cpp / ggml runtime

- Project: ggml-org/llama.cpp
- Source repository URL: https://github.com/ggml-org/llama.cpp
- Source tag: v0.7.0
- Source commit: 620d2225cc436ab0b001e3200e590e3b286ef9ab
- Included executable: llama-server (macOS Universal, arm64 and x86_64)
- License: MIT License
- Notes: Distributed as local inference runtime components used by the bundled Zenz and SmolLM2 GGUF models.

## Privacy note

Zenz live correction is designed to run locally. The bundled runtime is started as a local process and the HTTP inference endpoint is expected to bind to 127.0.0.1 only. User input is not intentionally sent to external servers by this feature.

English next-word suggestions use the same local runtime. They read only the text just before the cursor (at most 128 characters), after the same filter Zenz uses for its context, keep it in memory only, and never run in password fields, while Secure Event Input is on, in incognito or private input, in apps on the direct-input list, or when English suggestions are turned off.

Zenz feedback learning can be disabled in the settings UI. Left context is sanitized before being included in prompts; sensitive-looking context such as URLs, email addresses, file paths, tokens, and long numeric identifiers is rejected before prompt construction.