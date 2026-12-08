#!/bin/bash
# Build for Intel Data Center GPU Max (PVC) with AOT compilation.
# Uses Embree (hardware ray tracing) if third_party/embree is installed.
set -e
cd "$(dirname "$0")"
source /opt/intel/oneapi/setvars.sh >/dev/null 2>&1
EMB="$PWD/third_party/embree"
INC=(-I"$PWD/third_party/cgltf" -I"$PWD/third_party/stb")
# spir64_gen + "-device pvc": same AOT target as intel_gpu_pvc, but in the form
# Embree's prebuilt device library (libembree4_sycl.a) links against.
# pvc:small: keep every kernel in the 128-register mode. Left to choose ("auto"), the
# compiler moved the big ray kernels to the 256-register mode, which halves the threads
# per core. Forced small at 1080p: path tracer about 0.4 ms faster per frame, raymarch
# preview 13.3 -> 8.1 ms (docs/FINDINGS.md, "Register pressure").
FLAGS=(-fsycl -fsycl-targets=spir64_gen -Xsycl-target-backend=spir64_gen "-device pvc" -O3 -ffast-math
       -ftarget-register-alloc-mode=pvc:small "${INC[@]}")
LIBS=(-lX11 -ltbb -lvulkan)
if [ -f "$EMB/lib/libembree4.so" ]; then
  FLAGS+=(-DPVC_HAVE_EMBREE -I"$EMB/include" -Xclang -fsycl-allow-func-ptr)
  LIBS+=("$EMB/lib/libembree4_sycl.a" "$EMB/lib/libembree4.so" -Wl,-rpath,"$EMB/lib")
fi
# Optional: NPC dialogue from a language model on the CPU (llm.hpp), if llama.cpp is built in
# third_party/llama.cpp-build (see README: "Talking villagers").
LLM="$PWD/third_party/llama.cpp-build/bin"
if [ -f "$LLM/libllama.so" ]; then
  FLAGS+=(-DPVC_HAVE_LLM -I"$PWD/third_party/llama.cpp-src/include" -I"$PWD/third_party/llama.cpp-src/ggml/include")
  LIBS+=(-L"$LLM" -lllama -Wl,-rpath,"$LLM")
fi
# host-only asset libraries (glTF parser, PNG/JPEG decoder), compiled once
if [ ! -f build/assets_impl.o ] || [ assets_impl.cpp -nt build/assets_impl.o ]; then
  mkdir -p build && icpx -O2 "${INC[@]}" -c assets_impl.cpp -o build/assets_impl.o
fi
# Optional: EXTRA_FLAGS="-DFOO=1" OUT=/path/binary ./build.sh  (for experiments)
OUT="${OUT:-pvcgame}"
read -ra EXTRA <<< "${EXTRA_FLAGS:-}"
icpx "${FLAGS[@]}" "${EXTRA[@]}" main.cpp build/assets_impl.o -o "$OUT" "${LIBS[@]}" 2>&1 | grep -v 'Undefined function intel_' || true
test -x "$OUT"
