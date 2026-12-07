// Small float3 math usable from both host and SYCL device code.
#pragma once
#include <sycl/sycl.hpp>

struct V3 { float x, y, z; };
static inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline V3 operator-(V3 a) { return {-a.x, -a.y, -a.z}; }
static inline V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
static inline V3 mul(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline float len(V3 a) { return sycl::sqrt(dot(a, a)); }
static inline V3 norm(V3 a) { return a * sycl::rsqrt(dot(a, a)); }
static inline V3 cross(V3 a, V3 b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static inline V3 reflect(V3 d, V3 n) { return d - n * (2.f * dot(d, n)); }
static inline V3 vmin(V3 a, V3 b) { return {sycl::fmin(a.x, b.x), sycl::fmin(a.y, b.y), sycl::fmin(a.z, b.z)}; }
static inline V3 vmax(V3 a, V3 b) { return {sycl::fmax(a.x, b.x), sycl::fmax(a.y, b.y), sycl::fmax(a.z, b.z)}; }
static inline float comp(V3 a, int i) { return i == 0 ? a.x : (i == 1 ? a.y : a.z); }
