#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct TexCoord {
  float u = 0.0f, v = 0.0f;
};

enum class TextureWrap { Repeat, Clamp, Mirror };

struct TextureImage {
  int width = 0, height = 0;
  std::vector<uint32_t> pixels;
};

struct SurfaceMaterial {
  int color = -1;
  std::shared_ptr<const TextureImage> texture;
  TextureWrap wrapU = TextureWrap::Repeat, wrapV = TextureWrap::Repeat;
  bool twoSided = false;

  uint32_t sample(float u, float v) const;
};

struct ImportedModel {
  std::vector<std::array<float, 3>> positions;
  std::vector<TexCoord> texCoords;
  std::vector<SurfaceMaterial> materials;
  struct Face {
    int a, b, c;
    int material;
    std::array<int, 3> uv = {-1, -1, -1};
  };
  std::vector<Face> faces;
};

inline constexpr const char *modelFilePatterns[] = {
    "*.obj", "*.gltf", "*.glb", "*.fbx", "*.dae", "*.ply", "*.stl",
    "*.OBJ", "*.GLTF", "*.GLB", "*.FBX", "*.DAE", "*.PLY", "*.STL"};

ImportedModel importModel(const std::filesystem::path &path, std::string &error);
