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
// from where each texel's ray enters the world's top. A far map (kShadowFarN^2 texels over
// 2*kShadowFarR m) is baked a slice a frame and swapped in when done; shading uses it
// where the near map doesn't reach (sunShadowMapped). A texel whose march found nothing holds
// where it stopped plus kMapMiss: lit above that, unknown below.
#pragma once
#include "scene.hpp"

constexpr float kValleyH = 7.f;        // valley fog scale height (m)
constexpr float kShaftRange = 90.f;    // sampled part of each ray (m)
constexpr int kFogSamples = 12;
constexpr int kShadowN = 512;
constexpr float kShadowR = 100.f;
constexpr int kShadowFarN = 1024;
constexpr float kShadowFarR = 600.f;
constexpr int kShadowFarSlices = 32;  // frames per far-map bake
constexpr float kMapMiss = 1e6f;

// 0 (shadowed) .. 1 (lit) for the sun/moon at p, bilinear over 4 depth tests.
static inline float sunShadowAt(const SkyState &sk, V3 p, float bias = 0.3f) {
  if (!sk.shMap) return 1.f;
  const int N = sk.shN;
  V3 rel = p - sk.shC;
  float fu = dot(rel, sk.shU) / sk.shTexel + 0.5f * N - 0.5f, fv = dot(rel, sk.shV) / sk.shTexel + 0.5f * N - 0.5f;
  if (fu < 0.f || fv < 0.f || fu > N - 1.001f || fv > N - 1.001f) return 1.f;
  int a = int(fu), b = int(fv);
  float u = fu - a, v = fv - b;
  float lz = dot(rel, sk.lightDir) + bias;  // bias: a surface doesn't shadow itself
  const float *m = sk.shMap + size_t(b) * N + a;
  // (a march that found nothing: lit, as for the light shafts it always was)
  auto lit = [&](float d) { return lz > d || d > 0.5f * kMapMiss ? 1.f : 0.f; };
  return tmix(tmix(lit(m[0]), lit(m[1]), u), tmix(lit(m[N]), lit(m[N + 1]), u), v);
}

// One map: false if p is outside it or below where a texel's march gave up, else vis = 0..1.
static inline bool shadowMapVis(const float *map, int N, float texel, V3 rel, V3 U, V3 Vv, V3 L, float bias, float &vis) {
  const float fu = dot(rel, U) / texel + 0.5f * N - 0.5f, fv = dot(rel, Vv) / texel + 0.5f * N - 0.5f;
  if (!(fu >= 1.f && fv >= 1.f && fu <= N - 2.f && fv <= N - 2.f)) return false;
  const int a = int(fu), b = int(fv);
  const float u = fu - a, v = fv - b, lz = dot(rel, L) + bias;
  const float *m = map + size_t(b) * N + a;
  const float d[4] = {m[0], m[1], m[N], m[N + 1]};
  float l[4];
  for (int k = 0; k < 4; ++k) {
    if (d[k] > 0.5f * kMapMiss) {
      if (lz < d[k] - kMapMiss) return false;
      l[k] = 1.f;
    } else l[k] = lz > d[k] ? 1.f : 0.f;
  }
  vis = tmix(tmix(l[0], l[1], u), tmix(l[2], l[3], u), v);
  return true;
}

// The same lookup for shading, from the near map, else the far one: false where neither holds the answer (outside them,
// or not built this frame: sun too low, no atmosphere), else vis = 0..1.
// n: the surface normal, for a bias that grows as the surface turns from the light
// (the neighbouring texels' depths differ by up to a texel x tan(angle) on it).
static inline bool sunShadowMapped(const SkyState &sk, V3 p, V3 n, float &vis) {
  if (!sk.shMap || sk.lightDir.y < 0.03f || sk.valley + sk.shaft <= 0.f) return false;  // (bakeSunShadow's test)
  const float c = sycl::fmax(dot(n, sk.lightDir), 0.05f), tn = sycl::fmin(sycl::sqrt(1.f - c * c) / c, 8.f);
  if (shadowMapVis(sk.shMap, sk.shN, sk.shTexel, p - sk.shC, sk.shU, sk.shV, sk.lightDir, 0.3f + 1.5f * sk.shTexel * tn, vis)) return true;
  return sk.shFar && shadowMapVis(sk.shFar, kShadowFarN, sk.shFarTexel, p - sk.shFarC, sk.shFarU, sk.shFarV, sk.shFarL,
                                  0.3f + 1.5f * sk.shFarTexel * tn, vis);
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

// Smoke from the cooking fire (camera rays, in the fog pass): a thin column from the flames
// up kSmokeH m, widening and drifting with the breeze (towards +x+z, as the trees sway),
// billowing (noise scrolling upward) and thinning out. Lit by the sun or moon (shadow map,
// cloud shadow), the sky, and the fire from below. Only rays through its bounding cylinder
// do any work. Multiplies T and adds to ins (behind what's already in them: the fog).
constexpr float kSmokeH = 7.f, kSmokeDensity = 2.5f;
static inline V3 smokeAxis(V3 b, float h) { float dr = 0.09f * h + 0.022f * h * h; return V3{b.x + dr, b.y + h, b.z + dr}; }
static inline void smokeAlong(V3 o, V3 d, float tEnd, float jit, float time, float &T, V3 &ins) {
  const WorldState &w = gWorld.get();
  if (!w.open || w.fireLight < 0) return;
  const PointLight &F = w.lights[w.fireLight];
  const V3 b = F.pos + V3{0.f, 0.55f, 0.f};
  // bounding cylinder (vertical): around the axis's middle, wide enough for its drift
  const V3 mid = smokeAxis(b, 0.5f * kSmokeH), top = smokeAxis(b, kSmokeH);
  const float cr = 0.2f + 0.13f * kSmokeH + 0.75f * (top.x - b.x);
  const float ox = o.x - mid.x, oz = o.z - mid.z, a = d.x * d.x + d.z * d.z;
  if (a < 1e-8f) return;
  const float bb = (ox * d.x + oz * d.z) / a, c = (ox * ox + oz * oz - cr * cr) / a, disc = bb * bb - c;
  if (disc <= 0.f) return;
  float t0 = -bb - sycl::sqrt(disc), t1 = -bb + sycl::sqrt(disc);
  if (sycl::fabs(d.y) > 1e-6f) {  // and between the base and the top
    float y0 = (b.y - o.y) / d.y, y1 = (b.y + kSmokeH - o.y) / d.y;
    t0 = sycl::fmax(t0, sycl::fmin(y0, y1)); t1 = sycl::fmin(t1, sycl::fmax(y0, y1));
  } else if (o.y < b.y || o.y > b.y + kSmokeH) return;
  t0 = sycl::fmax(t0, 0.f); t1 = sycl::fmin(t1, tEnd);
  if (t1 <= t0) return;

  const SkyState &sk = w.sky;
  const V3 sunC = sk.lightCol * (0.25f * cloudShadow(b, sk.lightDir)), amb = skyColor(V3{0.f, 1.f, 0.f});
  const V3 fireI = F.emit * (F.radius * F.radius * 0.25f * sycl::fmax(sk.lamps, kFireDay) * fireFlicker(time));  // (emit x r^2 / 4: radiance per 1/D^2)
  constexpr int kN = 8;
  const float dt = (t1 - t0) / kN;
  V3 add{0, 0, 0}; float Ts = 1.f;
  for (int k = 0; k < kN; ++k) {
    const V3 p = o + d * (t0 + (k + jit) * dt);
    const float h = p.y - b.y;
    const V3 ax = smokeAxis(b, h);
    const float dx = p.x - ax.x, dz = p.z - ax.z, R = 0.18f + 0.13f * h;
    const float r2 = (dx * dx + dz * dz) / (R * R);
    if (r2 > 4.f) continue;
    const float n = gnoise(dx * 1.6f + h * 0.7f, h * 1.1f - time * 0.9f, 91u) + 0.5f * gnoise(dz * 3.1f, h * 2.3f - time * 1.6f, 92u);
    float rho = sycl::exp(-2.2f * r2) * (1.f - h / kSmokeH) * (1.f - h / kSmokeH) * tsmooth(0.f, 0.4f, h) * sycl::clamp(0.45f + 0.8f * n, 0.f, 1.6f);
    const float s = kSmokeDensity * rho;
    if (!(s > 0.f)) continue;
    const float al = sycl::exp(-s * dt);
    const V3 q = p - F.pos;
    const V3 lit = (sunC * sunShadowAt(sk, p) + amb) * 0.55f + fireI * (2.f / (dot(q, q) + 0.05f));  // grey smoke (albedo 0.55) + the fire's glow
    add = add + lit * (Ts * (1.f - al));
    Ts *= al;
  }
  ins = ins + add * T;
  T *= Ts;
}
