// Mesh materials and textures (glTF metallic-roughness subset).
//
// All textures live in one device buffer of RGBA8 texels; a TexInfo records
// where each texture starts. Sampling is bilinear with repeat wrapping. There
// are no mipmaps: the path tracer jitters every primary ray inside its pixel
// and averages frames, which antialiases texture detail over time.
#pragma once
#include "vecmath.hpp"
#include <cstdint>
#include <vector>

struct Material {
  V3 baseColor{1, 1, 1}; float metallic = 0.f;
  V3 emissive{0, 0, 0};  float roughness = 1.f;
  int baseTex = -1, mrTex = -1, emTex = -1, normTex = -1;  // texture indices, -1 = none
  float normScale = 1.f;     // glTF normalTexture.scale
  float alpha = 1.f;         // base color factor alpha
  float alphaCutoff = -1.f;  // < 0: opaque. Otherwise a cutout: surface exists where alpha >= cutoff
  float _pad = 0.f;
  bool alphaTested() const { return alphaCutoff >= 0.f; }
};

struct TexInfo { uint32_t offset; int w, h, _pad; };

struct MaterialSet {
  std::vector<Material> mats;
  std::vector<TexInfo> texs;
  std::vector<uint32_t> texels;  // RGBA8, little-endian (R in the low byte)

  MaterialSet() {
    // Material 0: the default (gold metal), used by procedural / OBJ meshes.
    Material gold;
    gold.baseColor = {1.0f, 0.76f, 0.33f}; gold.metallic = 1.f; gold.roughness = 0.2f;
    mats.push_back(gold);
  }
  int addTexture(int w, int h, const uint8_t *rgba) {
    TexInfo ti{uint32_t(texels.size()), w, h, 0};
    size_t n = size_t(w) * h;
    texels.resize(texels.size() + n);
    for (size_t i = 0; i < n; ++i)
      texels[ti.offset + i] = uint32_t(rgba[4 * i]) | uint32_t(rgba[4 * i + 1]) << 8 |
                              uint32_t(rgba[4 * i + 2]) << 16 | uint32_t(rgba[4 * i + 3]) << 24;
    texs.push_back(ti);
    return int(texs.size()) - 1;
  }
};

// Device-side view.
struct MaterialView {
  const Material *mats = nullptr;
  const TexInfo *texs = nullptr;
  const uint32_t *texels = nullptr;
};

struct SurfaceProps { V3 albedo; V3 emissive; float metallic; float roughness; };

static inline V3 texel(const MaterialView &mv, const TexInfo &t, int x, int y) {
  x %= t.w; if (x < 0) x += t.w;
  y %= t.h; if (y < 0) y += t.h;
  uint32_t c = mv.texels[t.offset + uint32_t(y) * uint32_t(t.w) + uint32_t(x)];
  return V3{float(c & 255u), float((c >> 8) & 255u), float((c >> 16) & 255u)} * (1.f / 255.f);
}

static inline V3 sampleTex(const MaterialView &mv, int tex, float u, float v) {
  const TexInfo t = mv.texs[tex];
  float fx = u * t.w - 0.5f, fy = v * t.h - 0.5f;
  float x0f = sycl::floor(fx), y0f = sycl::floor(fy);
  float ax = fx - x0f, ay = fy - y0f;
  int x0 = int(x0f), y0 = int(y0f);
  V3 a = texel(mv, t, x0, y0), b = texel(mv, t, x0 + 1, y0);
  V3 c = texel(mv, t, x0, y0 + 1), d = texel(mv, t, x0 + 1, y0 + 1);
  return (a * (1.f - ax) + b * ax) * (1.f - ay) + (c * (1.f - ax) + d * ax) * ay;
}

// Alpha channel, nearest texel (only used for cutout tests during traversal).
static inline float texAlpha(const MaterialView &mv, int tex, float u, float v) {
  const TexInfo t = mv.texs[tex];
  int x = int(sycl::floor(u * t.w)), y = int(sycl::floor(v * t.h));
  x %= t.w; if (x < 0) x += t.w;
  y %= t.h; if (y < 0) y += t.h;
  return float(mv.texels[t.offset + uint32_t(y) * uint32_t(t.w) + uint32_t(x)] >> 24) * (1.f / 255.f);
}

// Is the surface of material m present at (u, v)? (alpha cutout test)
static inline bool alphaPass(const MaterialView &mv, int m, float u, float v) {
  const Material &mat = mv.mats[m];
  if (mat.alphaCutoff < 0.f) return true;
  float a = mat.alpha;
  if (mat.baseTex >= 0) a *= texAlpha(mv, mat.baseTex, u, v);
  return a >= mat.alphaCutoff;
}

static inline V3 srgbToLinear(V3 c) {  // cheap gamma-2.2 approximation
  return {c.x * c.x * sycl::sqrt(c.x), c.y * c.y * sycl::sqrt(c.y), c.z * c.z * sycl::sqrt(c.z)};
}

static inline SurfaceProps evalMaterial(const MaterialView &mv, int m, float u, float v) {
  const Material mat = mv.mats[m];
  SurfaceProps s{mat.baseColor, mat.emissive, mat.metallic, mat.roughness};
  if (mat.baseTex >= 0) s.albedo = mul(s.albedo, srgbToLinear(sampleTex(mv, mat.baseTex, u, v)));
  if (mat.mrTex >= 0) {  // glTF: G = roughness, B = metallic (linear)
    V3 mr = sampleTex(mv, mat.mrTex, u, v);
    s.roughness *= mr.y; s.metallic *= mr.z;
  }
  if (mat.emTex >= 0) s.emissive = mul(s.emissive, srgbToLinear(sampleTex(mv, mat.emTex, u, v)));
  return s;
}
