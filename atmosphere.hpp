// Atmosphere: valley fog and light shafts (open world).
//
// Fog is integrated along each camera ray by its own kernel before shading:
// it adds the light scattered toward the camera and dims everything behind.
//   - valley fog: exponential height fog above sea level (thick in the morning),
//     patchy near the camera, analytic beyond kShaftRange
//   - light shafts: near the camera, the fog and a thin haze are sampled at
//     kFogSamples jittered points; each looks up the sun shadow map, so shadows of
//     trees and hills show as darker streaks between lit ones
// The sun shadow map is orthographic along lightDir, kShadowN^2 texels covering
// 2*kShadowR meters around the camera, rebuilt every frame by marching the scene
// from where each texel's ray enters the world's top.
#pragma once
#include "scene.hpp"

constexpr float kValleyH = 7.f;        // valley fog scale height (m)
constexpr float kShaftRange = 90.f;    // sampled part of each ray (m)
constexpr int kFogSamples = 12;
constexpr int kShadowN = 512;
constexpr float kShadowR = 100.f;

// 0 (shadowed) .. 1 (lit) for the sun/moon at p, bilinear over 4 depth tests.
static inline float sunShadowAt(const SkyState &sk, V3 p) {
  if (!sk.shMap) return 1.f;
  const int N = sk.shN;
  V3 rel = p - sk.shC;
  float fu = dot(rel, sk.shU) / sk.shTexel + 0.5f * N - 0.5f, fv = dot(rel, sk.shV) / sk.shTexel + 0.5f * N - 0.5f;
  if (fu < 0.f || fv < 0.f || fu > N - 1.001f || fv > N - 1.001f) return 1.f;
  int a = int(fu), b = int(fv);
  float u = fu - a, v = fv - b;
  float lz = dot(rel, sk.lightDir) + 0.3f;  // bias: a surface doesn't shadow itself
  const float *m = sk.shMap + size_t(b) * N + a;
  float l00 = lz > m[0] ? 1.f : 0.f, l10 = lz > m[1] ? 1.f : 0.f, l01 = lz > m[N] ? 1.f : 0.f, l11 = lz > m[N + 1] ? 1.f : 0.f;
  return tmix(tmix(l00, l10, u), tmix(l01, l11, u), v);
}

static inline float valleyAt(const SkyState &sk, float base, V3 p, float time) {
  float patch = 0.55f + 0.45f * gnoise(p.x * 0.012f + time * 0.01f, p.z * 0.012f, 71u);
  return sk.valley * sycl::exp(sycl::fmin(-(p.y - base) * (1.f / kValleyH), 20.f)) * sycl::fmax(patch, 0.f);
}

// Fog along o + d*t, t in [0, tEnd]: returns the transmittance, adds in-scattered light to ins.
static inline float fogAlong(V3 o, V3 d, float tEnd, float jit, float time, V3 &ins) {
  const WorldState &w = gWorld.get();
  const SkyState &sk = w.sky;
  const float base = w.terrain.water + 1.f;
  const V3 L = sk.lightDir;
  // Henyey-Greenstein (g 0.55: a bright glow toward the sun), times pi for lightCol's units
  const float g = 0.55f, den = 1.f + g * g - 2.f * g * dot(d, L);
  const float ph = 0.25f * (1.f - g * g) / (den * sycl::sqrt(den));
  const V3 sunC = sk.lightCol * (ph * cloudShadow(o + d * sycl::fmin(tEnd, 60.f), L));
  const V3 amb = skyColor(V3{0.f, 1.f, 0.f});
  float T = 1.f;
  ins = V3{0, 0, 0};
  const float tm = sycl::fmin(tEnd, kShaftRange), dt = tm / kFogSamples;
  for (int k = 0; k < kFogSamples; ++k) {
    V3 p = o + d * ((k + jit) * dt);
    float s = sk.shaft + valleyAt(sk, base, p, time);
    float a = sycl::exp(-s * dt);
    ins = ins + (sunC * sunShadowAt(sk, p) + amb) * (T * (1.f - a));
    T *= a;
  }
  // beyond: valley fog only, integrated analytically (average patchiness, no shadows)
  if (tEnd > tm && sk.valley > 0.f) {
    float t1 = sycl::fmin(tEnd, 4000.f), y0 = o.y - base;
    float e0 = sycl::fmin(-(y0 + d.y * tm) / kValleyH, 20.f), e1 = sycl::fmin(-(y0 + d.y * t1) / kValleyH, 20.f);
    float tau = sycl::fabs(d.y) < 1e-3f ? sycl::exp(e0) * (t1 - tm) : kValleyH * (sycl::exp(e0) - sycl::exp(e1)) / d.y;
    tau *= 0.55f * sk.valley;
    float a = sycl::exp(-sycl::fmax(tau, 0.f));
    ins = ins + (sunC + amb) * (T * (1.f - a));
    T *= a;
  }
  return T;
}
