#!/bin/bash
# Build and run tests/chat_try.cpp against third_party/llama.cpp-build (see llm.hpp).
cd "$(dirname "$0")/.."
L="$PWD/third_party/llama.cpp-build/bin"
g++ -O2 -std=c++17 -DPVC_HAVE_LLM -I third_party/llama.cpp-src/include -I third_party/llama.cpp-src/ggml/include \
  tests/chat_try.cpp -o build/chat_try -L"$L" -lllama -Wl,-rpath,"$L" -lpthread && build/chat_try "$@"
