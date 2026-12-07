// glTF 2.0 loader (.gltf / .glb) -> triangle soup + MaterialSet.
//
// Supported: every mesh node with its world transform, POSITION / NORMAL /
// TEXCOORD_0, indexed or not, and the metallic-roughness material model:
// base color, metallic-roughness and emissive (factors and textures, plus
// KHR_materials_emissive_strength), normal maps, alpha MASK cutouts (BLEND is
// treated as a cutout at 0.5).
// Not yet: KHR_texture_transform,
// skinning/morph targets, cameras/lights from the file.
#pragma once
#include "mesh.hpp"
#include <cgltf.h>
#include <stb_image.h>
#include <tbb/parallel_for.h>
#include <cstdio>
#include <string>
#include <vector>

inline bool loadGLTF(const std::string &path, std::vector<Tri> &out, MaterialSet &ms) {
  cgltf_options opt{};
  cgltf_data *data = nullptr;
  if (cgltf_parse_file(&opt, path.c_str(), &data) != cgltf_result_success) {
    fprintf(stderr, "glTF: cannot parse %s\n", path.c_str()); return false;
  }
  if (cgltf_load_buffers(&opt, data, path.c_str()) != cgltf_result_success) {
    fprintf(stderr, "glTF: cannot load buffers for %s\n", path.c_str()); cgltf_free(data); return false;
  }
  std::string dir = path.substr(0, path.find_last_of("/\\") + 1);

  // ---- images: decode all in parallel (big scenes have dozens of 2k-4k textures)
  struct Decoded { int w = 0, h = 0; unsigned char *px = nullptr; };
  std::vector<Decoded> dec(data->images_count);
  tbb::parallel_for(size_t(0), size_t(data->images_count), [&](size_t i) {
    const cgltf_image &im = data->images[i];
    int c;
    if (im.buffer_view) {
      const uint8_t *p = (const uint8_t *)im.buffer_view->buffer->data + im.buffer_view->offset;
      dec[i].px = stbi_load_from_memory(p, (int)im.buffer_view->size, &dec[i].w, &dec[i].h, &c, 4);
    } else if (im.uri && strncmp(im.uri, "data:", 5) != 0) {
      std::string uri = im.uri;
      cgltf_decode_uri(uri.data());
      uri.resize(strlen(uri.c_str()));
      dec[i].px = stbi_load((dir + uri).c_str(), &dec[i].w, &dec[i].h, &c, 4);
    }
    if (!dec[i].px) fprintf(stderr, "glTF: image %zu (%s) could not be decoded\n", i, im.uri ? im.uri : "embedded");
  });
  std::vector<int> imageToTex(data->images_count, -1);
  for (size_t i = 0; i < data->images_count; ++i)
    if (dec[i].px) { imageToTex[i] = ms.addTexture(dec[i].w, dec[i].h, dec[i].px); stbi_image_free(dec[i].px); }
  auto texOf = [&](const cgltf_texture_view &tv) -> int {
    if (!tv.texture || !tv.texture->image) return -1;
    return imageToTex[tv.texture->image - data->images];
  };

  // ---- materials (glTF material i -> MaterialSet index first + i)
  const int first = (int)ms.mats.size();
  Material fallback;  // for primitives without a material: plain light grey
  fallback.baseColor = {0.8f, 0.8f, 0.8f}; fallback.roughness = 0.6f;
  for (size_t i = 0; i < data->materials_count; ++i) {
    const cgltf_material &gm = data->materials[i];
    Material m;
    if (gm.has_pbr_metallic_roughness) {
      const auto &pbr = gm.pbr_metallic_roughness;
      m.baseColor = {pbr.base_color_factor[0], pbr.base_color_factor[1], pbr.base_color_factor[2]};
      m.metallic = pbr.metallic_factor;
      m.roughness = pbr.roughness_factor;
      m.baseTex = texOf(pbr.base_color_texture);
      m.mrTex = texOf(pbr.metallic_roughness_texture);
    }
    float es = gm.has_emissive_strength ? gm.emissive_strength.emissive_strength : 1.f;
    m.emissive = V3{gm.emissive_factor[0], gm.emissive_factor[1], gm.emissive_factor[2]} * es;
    m.emTex = texOf(gm.emissive_texture);
    m.normTex = texOf(gm.normal_texture);
    if (m.normTex >= 0 && gm.normal_texture.scale != 0.f) m.normScale = gm.normal_texture.scale;
    if (gm.has_pbr_metallic_roughness) m.alpha = gm.pbr_metallic_roughness.base_color_factor[3];
    // MASK: the glTF cutoff. BLEND is approximated as a cutout at 0.5 (true
    // transparency would need its own ray continuation in the path tracer).
    if (gm.alpha_mode == cgltf_alpha_mode_mask) m.alphaCutoff = gm.alpha_cutoff;
    else if (gm.alpha_mode == cgltf_alpha_mode_blend) m.alphaCutoff = 0.5f;
    ms.mats.push_back(m);
  }
  const int fallbackIdx = (int)ms.mats.size();
  ms.mats.push_back(fallback);

  // ---- geometry: every node that references a mesh, in world space
  out.clear();
  for (size_t ni = 0; ni < data->nodes_count; ++ni) {
    const cgltf_node &node = data->nodes[ni];
    if (!node.mesh) continue;
    float M[16];
    cgltf_node_transform_world(&node, M);  // column-major
    auto xfP = [&](V3 p) { return V3{M[0] * p.x + M[4] * p.y + M[8] * p.z + M[12], M[1] * p.x + M[5] * p.y + M[9] * p.z + M[13],
                                     M[2] * p.x + M[6] * p.y + M[10] * p.z + M[14]}; };
    // normals: upper 3x3 (exact for rotation + uniform scale; good enough otherwise)
    auto xfN = [&](V3 n) { V3 r{M[0] * n.x + M[4] * n.y + M[8] * n.z, M[1] * n.x + M[5] * n.y + M[9] * n.z,
                                M[2] * n.x + M[6] * n.y + M[10] * n.z};
                           float l = std::sqrt(dot(r, r)); return l > 0 ? r * (1.f / l) : V3{0, 1, 0}; };

    for (size_t pi = 0; pi < node.mesh->primitives_count; ++pi) {
      const cgltf_primitive &prim = node.mesh->primitives[pi];
      if (prim.type != cgltf_primitive_type_triangles) continue;
      const cgltf_accessor *aP = nullptr, *aN = nullptr, *aT = nullptr;
      for (size_t a = 0; a < prim.attributes_count; ++a) {
        const auto &at = prim.attributes[a];
        if (at.type == cgltf_attribute_type_position) aP = at.data;
        else if (at.type == cgltf_attribute_type_normal) aN = at.data;
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) aT = at.data;
      }
      if (!aP) continue;
      size_t nv = aP->count;
      std::vector<V3> P(nv), N(nv, V3{0, 0, 0});
      std::vector<float> UV(2 * nv, 0.f);
      for (size_t v = 0; v < nv; ++v) {
        float f[3]; cgltf_accessor_read_float(aP, v, f, 3); P[v] = xfP({f[0], f[1], f[2]});
        if (aN) { cgltf_accessor_read_float(aN, v, f, 3); N[v] = xfN({f[0], f[1], f[2]}); }
        if (aT) cgltf_accessor_read_float(aT, v, &UV[2 * v], 2);
      }
      size_t ni2 = prim.indices ? prim.indices->count : nv;
      std::vector<uint32_t> I(ni2);
      for (size_t k = 0; k < ni2; ++k) I[k] = prim.indices ? (uint32_t)cgltf_accessor_read_index(prim.indices, k) : (uint32_t)k;
      if (!aN) {  // smooth normals from area-weighted faces
        for (size_t k = 0; k + 2 < ni2; k += 3) {
          V3 fn = cross(P[I[k + 1]] - P[I[k]], P[I[k + 2]] - P[I[k]]);
          for (int c = 0; c < 3; ++c) N[I[k + c]] = N[I[k + c]] + fn;
        }
        for (auto &n : N) { float l = std::sqrt(dot(n, n)); n = l > 0 ? n * (1.f / l) : V3{0, 1, 0}; }
      }
      int mat = prim.material ? first + int(prim.material - data->materials) : fallbackIdx;
      for (size_t k = 0; k + 2 < ni2; k += 3) {
        uint32_t a = I[k], b = I[k + 1], c = I[k + 2];
        Tri t{P[a], P[b], P[c], N[a], N[b], N[c]};
        float uv[6] = {UV[2 * a], UV[2 * a + 1], UV[2 * b], UV[2 * b + 1], UV[2 * c], UV[2 * c + 1]};
        std::copy(uv, uv + 6, t.uv);
        t.mat = mat;
        out.push_back(t);
      }
    }
  }
  printf("glTF: %s: %zu triangles, %zu materials, %zu textures (%.1f MB of texels)\n", path.c_str(), out.size(),
         data->materials_count, ms.texs.size(), ms.texels.size() * 4 / 1048576.0);
  cgltf_free(data);
  return !out.empty();
}
