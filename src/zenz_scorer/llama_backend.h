#ifndef MOZC_ZENZ_SCORER_LLAMA_BACKEND_H_
#define MOZC_ZENZ_SCORER_LLAMA_BACKEND_H_

#include <string>

#include "zenz_scorer/posix_server.h"

namespace mozc {
namespace zenz_scorer {

struct LlamaBackendOptions {
  int port = 0;
  std::string api_key;
  int n_predict = 64;
  // English next-word mode (see LlamaHttpCompletionRequest::next_token_count):
  // the number of next tokens to return, and text put before every prompt.
  int next_token_count = 0;
  std::string prompt_prefix;
};

// Creates the POSIX scorer backend that forwards one ZNZ1 request to the
// non-streaming /completion endpoint of a localhost llama-server.
PosixZenzBackend CreateLlamaHttpBackend(LlamaBackendOptions options);

}  // namespace zenz_scorer
}  // namespace mozc

#endif  // MOZC_ZENZ_SCORER_LLAMA_BACKEND_H_
