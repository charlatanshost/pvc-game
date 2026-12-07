// Host-only implementations of the single-header asset libraries.
// Compiled separately (no -fsycl) so the SYCL device compiler never sees them.
#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#include <stb_image.h>
