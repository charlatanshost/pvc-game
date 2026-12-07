#!/bin/bash
# Optional: talking villagers from a language model on the CPU (see README, "Talking villagers").
# Builds llama.cpp (CPU only) into third_party/ and downloads PrismML's Bonsai 8B,
# a 1-bit model (Q1_0, 1.16 GB, Apache-2.0). Then rebuild the game: ./build.sh
set -e
cd "$(dirname "$0")/third_party"
LLAMA_COMMIT=aa16847d7c49c1094d076dc8e1cdd2413b485a98  # tested; any recent llama.cpp with Q1_0 should work
if [ ! -d llama.cpp-src ]; then
  git clone https://github.com/ggml-org/llama.cpp.git llama.cpp-src
  git -C llama.cpp-src checkout -q "$LLAMA_COMMIT" || echo "commit not found: using the latest llama.cpp"
fi
cmake -S llama.cpp-src -B llama.cpp-build -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=ON -DGGML_NATIVE=ON -DLLAMA_BUILD_SERVER=OFF -DLLAMA_BUILD_TESTS=OFF -DLLAMA_CURL=OFF -DLLAMA_OPENSSL=OFF
cmake --build llama.cpp-build -j "$(nproc)" --target llama llama-bench
mkdir -p models/bonsai-8b
M=models/bonsai-8b/Bonsai-8B-Q1_0.gguf
[ -s "$M" ] || curl -L --fail -o "$M" "https://huggingface.co/prism-ml/Bonsai-8B-gguf/resolve/main/Bonsai-8B-Q1_0.gguf"
echo "done: now run ./build.sh"
