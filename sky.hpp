// Sky and time of day.
//
// A physically based single-scattering atmosphere (Rayleigh + Mie, planet
// shadow for twilight) is integrated on the GPU into a small lat-long table
// every frame, for the sun and the moon. Every sky lookup in the path tracer
// is then one bilinear fetch. The host moves the sun with the time of day and
// gives the path tracer one light to sample: the sun by day, the moon by night.
#pragma once
#include "vecmath.hpp"
#include "terrain.hpp"
#include <cmath>

struct SkyState {
  V3 lightDir; float fog;      // light for next-event estimation (unit); fog density per meter (0 = none)
  V3 lightCol; float rayTop;   // its color/strength; rays above rayTop going up can't hit anything
  V3 sunDir; float night;      // night: star brightness 0..1
  V3 sunDisk; float exposure;  // radiance of the visible sun disk
  V3 moonDir; float _p0;
  V3 moonDisk; float _p1;
  const sycl::float4 *lut;     // null: the fixed gallery sky
  int lutW, lutH, furnace;       // furnace: 1 = white furnace test (PVC_FURNACE): sky 1 everywhere, all white
  V3 cam; float grassR;        // camera position; grass is drawn within grassR of it (0 = none)
  const float *clouds;         // cloud map: tileable noise, cloudN^2 texels of cloudCell meters (null = no clouds)
  int cloudN; float cloudCell;
  float cover;                 // cloud cover 0 (clear) .. 1 (overcast)
  float cloudOffX, cloudOffZ;  // wind drift of the cloud map (meters)
  float cloudTime;             // seconds, for the cloud detail's slow churn
  float wet;                   // rain: 0 dry .. 1 soaked (darker, glossier ground)
  float lamps;                 // lamp brightness 0 (off, daytime) .. 1 (night)
  // atmosphere (atmosphere.hpp): valley fog and light shafts
  float valley;                // valley fog density at its base (per meter; 0 = none)
  float shaft;                 // thin haze near the camera that shows light shafts (per meter)
  const float *shMap;          // sun shadow map: per texel, the occluder's coordinate along lightDir (null = none)
  int shN; float shTexel;      // texels per side, texel size (m)
  V3 shC; V3 shU; V3 shV;      // map center (snapped to texels) and its axes (both perpendicular to lightDir)
  const float *shFar;          // the far sun shadow map (null = none yet): baked over several frames, so its own
  float shFarTexel;            // light direction, center and axes (atmosphere.hpp)
  V3 shFarC, shFarU, shFarV, shFarL;
  // the season (errand.hpp seasonLook), each 0..1: spring's young green, dry grass, the share of
  // broadleaf trees turned (golden to rust), turned leaves gone brown, snow cover; bloom: flowers (0..1.3)
  float fresh, dry, turn, wither, snow, bloom;
};

// ---- clouds -------------------------------------------------------------------
// A layer between kCloudBase and kCloudTop. Shape = a tileable 2D noise map (baked
// once) thresholded by `cover` (sets where clouds are and how tall they grow),
// eroded by a cheap 3D value noise. See cloudDensity / cloudsAlong in scene.hpp.
constexpr float kCloudBase = 1500.f, kCloudTop = 2700.f;

// periodic 2D gradient noise (period P lattice cells), for a seamless map
static inline float gnoiseP(float x, float y, int P, uint32_t s) {
  float fx = sycl::floor(x), fy = sycl::floor(y);
  int ix = int(fx), iy = int(fy);
  float u = x - fx, v = y - fy;
  auto grad = [&](int i, int j, float dx, float dy) {
    uint32_t hh = thash2(((ix + i) % P + P) % P, ((iy + j) % P + P) % P, s);
    float a = float(hh & 0xffffu) * (6.2831853f / 65536.f);
    return sycl::cos(a) * dx + sycl::sin(a) * dy;
  };
  float n00 = grad(0, 0, u, v), n10 = grad(1, 0, u - 1.f, v);
  float n01 = grad(0, 1, u, v - 1.f), n11 = grad(1, 1, u - 1.f, v - 1.f);
  float su = u * u * u * (u * (u * 6.f - 15.f) + 10.f), sv = v * v * v * (v * (v * 6.f - 15.f) + 10.f);
  return 1.4f * tmix(tmix(n00, n10, su), tmix(n01, n11, su), sv);
}
class CloudMap {
 public:
  float *map = nullptr;
  int n; float cell;
  // n^2 texels of `cell` meters (default: 512 x 40 m = a 20 km tile)
  CloudMap(sycl::queue &q, int n_ = 512, float cell_ = 40.f) : n(n_), cell(cell_), q_(q) {
    map = sycl::malloc_device<float>(n * n, q);
    float *m = map; int N = n;
    q.parallel_for(sycl::range<2>(N, N), [=](sycl::id<2> id) {
      float u = (id[1] + 0.5f) / N, v = (id[0] + 0.5f) / N;
      float sum = 0.f, a = 0.5f;
      int P = 7;  // lattice cells per tile at the first octave (about 3 km clouds)
      for (int o = 0; o < 5; ++o) {
        sum += a * gnoiseP(u * P, v * P, P, 900u + 31u * o);
        P *= 2; a *= 0.5f;
      }
      m[id[0] * N + id[1]] = 0.5f + 0.8f * sum;
    }).wait();
  }
  ~CloudMap() { q_.wait(); sycl::free(map, q_); }
 private:
  sycl::queue &q_;
};

namespace atmo {
constexpr float kR = 6360e3f, kRa = 6420e3f, kHr = 7994.f, kHm = 1200.f, kBetaM = 21e-6f, kMieG = 0.76f;
constexpr float kBR[3] = {5.8e-6f, 13.5e-6f, 33.1e-6f};
constexpr float kSkyScale = 1.0f;  // overall sky brightness
constexpr float kMaxView = 120e3f;  // view rays integrate at most this far (m)
}

// lat-long table layout: u = azimuth, v = sqrt-warped elevation (more rows near the horizon)
static inline V3 skyDirFromUV(float u, float v) {
  float phi = u * 6.2831853f - 3.14159265f;
  float s = v * 2.f - 1.f;
  float y = s < 0.f ? -s * s : s * s;
  float r = sycl::sqrt(sycl::fmax(1.f - y * y, 0.f));
  return {sycl::cos(phi) * r, y, sycl::sin(phi) * r};
}
static inline V3 skyLookup(const SkyState &sk, V3 d) {
  float u = (sycl::atan2(d.z, d.x) + 3.14159265f) * (1.f / 6.2831853f);
  float sy = sycl::clamp(d.y, -1.f, 1.f);
  float s = sy < 0.f ? -sycl::sqrt(-sy) : sycl::sqrt(sy);
  float v = (s + 1.f) * 0.5f;
  float fx = u * sk.lutW - 0.5f, fy = sycl::clamp(v * sk.lutH - 0.5f, 0.f, sk.lutH - 1.001f);
  float flx = sycl::floor(fx);
  int x0 = int(flx), y0 = int(fy);
  float a = fx - flx, b = fy - y0;
  int xa = (x0 % sk.lutW + sk.lutW) % sk.lutW, xb = (xa + 1) % sk.lutW;
  const sycl::float4 *r0 = sk.lut + y0 * sk.lutW, *r1 = r0 + sk.lutW;
  sycl::float4 c = (r0[xa] * (1.f - a) + r0[xb] * a) * (1.f - b) + (r1[xa] * (1.f - a) + r1[xb] * a) * b;
  return {c.x(), c.y(), c.z()};
}

// far intersection of a ray starting inside a sphere centered at the origin
static inline float atmoExit(V3 o, V3 d, float r) {
  float b = dot(o, d), c = dot(o, o) - r * r;
  return -b + sycl::sqrt(sycl::fmax(b * b - c, 0.f));
}
// single scattering toward the viewer (2 m above the ground) along d, lit from L with intensity I
static inline V3 atmoScatter(V3 d, V3 L, float I) {
  using namespace atmo;
  V3 o{0.f, kR + 2.f, 0.f};
  // Capped: single scattering over the full ~1000 km horizontal path extincts too much
  // blue and leaves an olive band at the horizon (real skies stay whitish there
  // through multiple scattering, which this doesn't model).
  float tmax = sycl::fmin(atmoExit(o, d, kRa), kMaxView);
  const int N = 16, NL = 6;
  float ds = tmax / N, odR = 0.f, odM = 0.f;
  V3 sumR{0, 0, 0}, sumM{0, 0, 0};
  for (int i = 0; i < N; ++i) {
    V3 x = o + d * (ds * (i + 0.5f));
    float hgt = len(x) - kR;
    float hr = sycl::exp(-hgt / kHr) * ds, hm = sycl::exp(-hgt / kHm) * ds;
    odR += hr; odM += hm;
    // planet shadow: the light ray from x goes into the ground
    float b = dot(x, L), c = dot(x, x) - kR * kR;
    if (b < 0.f && b * b - c > 0.f) continue;
    float tl = atmoExit(x, L, kRa), dl = tl / NL, lR = 0.f, lM = 0.f;
    for (int j = 0; j < NL; ++j) {
      float hl = len(x + L * (dl * (j + 0.5f))) - kR;
      lR += sycl::exp(-hl / kHr) * dl; lM += sycl::exp(-hl / kHm) * dl;
    }
    float tm = kBetaM * 1.1f * (odM + lM), tr = odR + lR;
    V3 att{sycl::exp(-(kBR[0] * tr + tm)), sycl::exp(-(kBR[1] * tr + tm)), sycl::exp(-(kBR[2] * tr + tm))};
    sumR = sumR + att * hr; sumM = sumM + att * hm;
  }
  float mu = dot(d, L);
  float pR = 3.f / (16.f * 3.14159265f) * (1.f + mu * mu);
  float g = kMieG;
  float pM = 3.f / (8.f * 3.14159265f) * ((1.f - g * g) * (1.f + mu * mu)) /
             ((2.f + g * g) * sycl::pow(sycl::fmax(1.f + g * g - 2.f * g * mu, 1e-4f), 1.5f));
  return (mul(sumR, V3{kBR[0], kBR[1], kBR[2]}) * pR + sumM * (kBetaM * pM)) * (I * kSkyScale);
}

constexpr float kMoonIntensity = 0.004f;  // relative to the sun

class SkyLUT {
 public:
  sycl::float4 *lut = nullptr;
  int w, h;
  SkyLUT(sycl::queue &q, int w_ = 256, int h_ = 128) : w(w_), h(h_), q_(q) { lut = sycl::malloc_device<sycl::float4>(w * h, q); }
  ~SkyLUT() { q_.wait(); sycl::free(lut, q_); }
  // In-order queue: runs after the previous frame's rendering and before this one's.
  void update(V3 sunDir, V3 moonDir) {
    sycl::float4 *out = lut; int W = w, H = h;
    q_.parallel_for(sycl::range<2>(H, W), [=](sycl::id<2> id) {
      int y = int(id[0]), x = int(id[1]);
      V3 d = skyDirFromUV((x + 0.5f) / W, (y + 0.5f) / H);
      float dy = d.y;
      V3 dd = d;
      if (dd.y < 0.02f) { dd.y = 0.02f; dd = norm(dd); }  // below the horizon: reuse the horizon, darkened
      V3 c = atmoScatter(dd, sunDir, 20.f) + atmoScatter(dd, moonDir, 20.f * kMoonIntensity) + V3{0.0006f, 0.0009f, 0.0018f};
      // below the horizon: the open world's sea and fog cover it; keep the horizon haze
      // (darkening it showed a brown band where far rays run out of range)
      (void)dy;
      out[y * W + x] = sycl::float4{c.x, c.y, c.z, 0.f};
    });
  }
 private:
  sycl::queue &q_;
};

// ---- host: time of day -> sun, moon, light, exposure -------------------------
// hour: 0..24. The sun rises in the east (+x) at 6, is highest at 12 (toward -z), sets at 18.
inline SkyState skyForTime(float hour, const sycl::float4 *lut, int lw, int lh, float rayTop, float fog) {
  auto nrm = [](V3 v) { float l = std::sqrt(dot(v, v)); return v * (1.f / l); };
  auto smooth = [](float a, float b, float x) { float t = std::fmin(std::fmax((x - a) / (b - a), 0.f), 1.f); return t * t * (3 - 2 * t); };
  float a = (hour - 6.f) / 24.f * 6.2831853f;
  V3 sun = nrm(V3{std::cos(a), std::sin(a) * 0.92f, -std::sin(a) * 0.38f - 0.1f});
  V3 moon = nrm(V3{-sun.x + 0.15f, -sun.y, -sun.z + 0.1f});
  // sun color: transmittance through the air mass along its path (Kasten-Young)
  float zen = std::fmin(std::acos(std::fmin(std::fmax(sun.y, -1.f), 1.f)) * 57.29578f, 90.f);
  float am = 1.f / (std::cos(zen / 57.29578f) + 0.50572f * std::pow(96.07995f - zen, -1.6364f));
  V3 T;
  for (int c = 0; c < 3; ++c) {
    float tau = (atmo::kBR[c] * atmo::kHr + atmo::kBetaM * 1.1f * atmo::kHm) * am;
    (&T.x)[c] = std::exp(-tau);
  }
  float sunUp = smooth(-0.03f, 0.04f, sun.y), moonUp = smooth(-0.03f, 0.08f, moon.y);
  V3 sunCol = T * (2.3f * sunUp);
  V3 moonCol = V3{0.05f, 0.06f, 0.085f} * moonUp;
  SkyState s{};
  bool day = sun.y > -0.02f;
  s.lightDir = day ? sun : moon;
  s.lightCol = day ? sunCol : moonCol;
  s.sunDir = sun; s.moonDir = moon;
  s.sunDisk = sunCol * 40.f;
  s.moonDisk = V3{0.9f, 0.9f, 0.85f} * (3.f * moonUp);
  float night = 1.f - smooth(-0.15f, 0.05f, sun.y);
  s.night = night;
  s.lamps = smooth(0.15f, 0.6f, night);  // lamps come on at dusk
  s.exposure = 0.6f * (1.f + 7.f * night);
  s.fog = fog; s.rayTop = rayTop;
  s.lut = lut; s.lutW = lw; s.lutH = lh;
  return s;
}
