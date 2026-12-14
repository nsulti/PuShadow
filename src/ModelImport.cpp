#include "ModelImport.h"

#include <assimp/DefaultIOSystem.h>
#include <assimp/Importer.hpp>
#include <assimp/MemoryIOWrapper.h>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 16384
#include <stb_image.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <unordered_map>

namespace {

std::string lowercase(std::string value) {
  for (char &ch : value)
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  return value;
}

class ObjWithFallbackMaterial final : public Assimp::IOSystem {
  Assimp::DefaultIOSystem disk;
  std::string filename, contents;

public:
  ObjWithFallbackMaterial(std::string file, std::string data)
      : filename(std::move(file)), contents(std::move(data)) {}

  bool Exists(const char *file) const override { return disk.Exists(file); }
  char getOsSeparator() const override { return disk.getOsSeparator(); }
  Assimp::IOStream *Open(const char *file, const char *mode) override {
    if (filename == file && mode[0] == 'r')
      return new Assimp::MemoryIOStream(
          reinterpret_cast<const uint8_t *>(contents.data()), contents.size());
    return disk.Open(file, mode);
  }
  void Close(Assimp::IOStream *stream) override { disk.Close(stream); }
};

void applyObjMaterialFallback(Assimp::Importer &importer, const std::filesystem::path &path) {
  auto mtlPath = path;
  mtlPath.replace_extension(".mtl");
  std::ifstream mtl(mtlPath);
  std::string material, line;
  while (std::getline(mtl, line)) {
    std::istringstream tokens(line.substr(0, line.find('#')));
    std::string directive, name;
    if (tokens >> directive && directive == "newmtl" && tokens >> name) {
      if (!material.empty())
        return;
      material = name;
    }
  }
  if (material.empty())
    return;

  std::ifstream obj(path, std::ios::binary);
  std::string contents((std::istreambuf_iterator<char>(obj)), {});
  if (contents.empty())
    return;
  std::istringstream lines(contents);
  while (std::getline(lines, line)) {
    const auto start = line.find_first_not_of(" \t");
    if (start != std::string::npos && line.compare(start, 6, "mtllib") == 0)
      return;
  }
  importer.SetIOHandler(new ObjWithFallbackMaterial(path.u8string(),
      "mtllib " + mtlPath.filename().u8string() + "\nusemtl " + material + "\n" + contents));
}

TextureWrap wrapMode(aiTextureMapMode mode) {
  if (mode == aiTextureMapMode_Clamp || mode == aiTextureMapMode_Decal)
    return TextureWrap::Clamp;
  return mode == aiTextureMapMode_Mirror ? TextureWrap::Mirror : TextureWrap::Repeat;
}

float wrapCoordinate(float value, TextureWrap mode) {
  if (!std::isfinite(value))
    return 0.0f;
  if (mode == TextureWrap::Clamp)
    return std::clamp(value, 0.0f, 1.0f);
  if (mode == TextureWrap::Mirror) {
    value = std::abs(std::fmod(value, 2.0f));
    return value > 1.0f ? 2.0f - value : value;
  }
  return value - std::floor(value);
}

std::shared_ptr<TextureImage> decodeImage(const unsigned char *data, int size) {
  int width, height;
  std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> rgb(
      stbi_load_from_memory(data, size, &width, &height, nullptr, STBI_rgb),
      stbi_image_free);
  if (!rgb)
    return {};
  auto image = std::make_shared<TextureImage>();
  image->width = width;
  image->height = height;
  image->pixels.resize(static_cast<size_t>(width) * height);
  for (size_t i = 0; i < image->pixels.size(); ++i)
    image->pixels[i] = (rgb.get()[3 * i] << 16) | (rgb.get()[3 * i + 1] << 8) |
                       rgb.get()[3 * i + 2];
  return image;
}

std::shared_ptr<TextureImage> loadImage(const aiScene &scene,
                                       const std::filesystem::path &parent,
                                       const std::string &reference) {
  if (const aiTexture *embedded = scene.GetEmbeddedTexture(reference.c_str())) {
    if (!embedded->pcData || embedded->mWidth == 0)
      return {};
    if (embedded->mHeight == 0) {
      if (embedded->mWidth > std::numeric_limits<int>::max())
        return {};
      return decodeImage(reinterpret_cast<const unsigned char *>(embedded->pcData),
                         static_cast<int>(embedded->mWidth));
    }
    if (embedded->mWidth > STBI_MAX_DIMENSIONS || embedded->mHeight > STBI_MAX_DIMENSIONS)
      return {};
    auto image = std::make_shared<TextureImage>();
    image->width = embedded->mWidth;
    image->height = embedded->mHeight;
    image->pixels.resize(static_cast<size_t>(image->width) * image->height);
    for (size_t i = 0; i < image->pixels.size(); ++i) {
      const auto &p = embedded->pcData[i];
      image->pixels[i] = (p.r << 16) | (p.g << 8) | p.b;
    }
    return image;
  }

  std::string relative = reference;
  std::replace(relative.begin(), relative.end(), '\\', '/');
  const auto path = std::filesystem::u8path(relative);
  std::ifstream file(parent / path, std::ios::binary | std::ios::ate);
  if (!file) {
    file.open(parent / path.filename(), std::ios::binary | std::ios::ate);
  }
  const auto size = file.tellg();
  if (size <= 0 || size > std::numeric_limits<int>::max())
    return {};
  std::vector<unsigned char> bytes(static_cast<size_t>(size));
  file.seekg(0);
  if (!file.read(reinterpret_cast<char *>(bytes.data()), bytes.size()))
    return {};
  return decodeImage(bytes.data(), static_cast<int>(bytes.size()));
}

int packColor(aiColor3D color) {
  auto channel = [](float value) {
    return std::isfinite(value) ? static_cast<int>(std::clamp(value, 0.0f, 1.0f) * 255.0f) : 255;
  };
  return (channel(color.r) << 16) | (channel(color.g) << 8) | channel(color.b);
}

}

uint32_t SurfaceMaterial::sample(float u, float v) const {
  const int x = std::min(texture->width - 1,
                         static_cast<int>(wrapCoordinate(u, wrapU) * texture->width));
  const int y = std::min(texture->height - 1,
                         static_cast<int>((1.0f - wrapCoordinate(v, wrapV)) * texture->height));
  return texture->pixels[static_cast<size_t>(y) * texture->width + x];
}

ImportedModel importModel(const std::filesystem::path &path, std::string &error) {
  error.clear();
  const auto extension = lowercase(path.extension().u8string());
  if (extension.empty() || std::none_of(std::begin(modelFilePatterns), std::end(modelFilePatterns),
      [&](const char *pattern) { return extension == pattern + 1; })) {
    error = "Unsupported model format: " + extension;
    return {};
  }

  Assimp::Importer importer;
  importer.SetPropertyBool(AI_CONFIG_PP_PTV_KEEP_HIERARCHY, true);
  if (extension == ".obj")
    applyObjMaterialFallback(importer, path);
  const aiScene *scene = importer.ReadFile(path.u8string(),
      aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
      aiProcess_PreTransformVertices | aiProcess_TransformUVCoords |
      aiProcess_ValidateDataStructure);
  if (!scene || !scene->HasMeshes()) {
    error = importer.GetErrorString();
    if (error.empty())
      error = "The file contains no meshes.";
    return {};
  }

  ImportedModel model;
  model.materials.resize(scene->mNumMaterials);
  std::vector<unsigned> uvChannels(scene->mNumMaterials);
  std::unordered_map<std::string, std::shared_ptr<TextureImage>> textures;
  for (unsigned i = 0; i < scene->mNumMaterials; ++i) {
    const aiMaterial &source = *scene->mMaterials[i];
    auto &material = model.materials[i];
    aiString name;
    source.Get(AI_MATKEY_NAME, name);
    aiColor3D tint;
    if (!(extension == ".obj" && std::string(name.C_Str()) == AI_DEFAULT_MATERIAL_NAME) &&
        (source.Get(AI_MATKEY_BASE_COLOR, tint) == AI_SUCCESS ||
         source.Get(AI_MATKEY_COLOR_DIFFUSE, tint) == AI_SUCCESS))
      material.color = packColor(tint);
    int twoSided = 0;
    source.Get(AI_MATKEY_TWOSIDED, twoSided);
    material.twoSided = twoSided != 0;

    aiString reference;
    aiTextureMapMode modes[] = {aiTextureMapMode_Wrap, aiTextureMapMode_Wrap};
    aiTextureMapping mapping = aiTextureMapping_UV;
    const auto type = source.GetTextureCount(aiTextureType_BASE_COLOR) ?
        aiTextureType_BASE_COLOR : aiTextureType_DIFFUSE;
    if (source.GetTexture(type, 0, &reference, &mapping, &uvChannels[i],
                          nullptr, nullptr, modes) == AI_SUCCESS &&
        reference.length && mapping == aiTextureMapping_UV) {
      const auto [it, inserted] = textures.try_emplace(reference.C_Str());
      if (inserted)
        it->second = loadImage(*scene, path.parent_path(), it->first);
      material.texture = it->second;
      material.wrapU = wrapMode(modes[0]);
      material.wrapV = wrapMode(modes[1]);
    }
  }

  for (unsigned m = 0; m < scene->mNumMeshes; ++m) {
    const aiMesh &mesh = *scene->mMeshes[m];
    if (!(mesh.mPrimitiveTypes & aiPrimitiveType_TRIANGLE))
      continue;
    if (mesh.mNumVertices > std::numeric_limits<int>::max() - model.positions.size()) {
      error = "The model has too many vertices.";
      return {};
    }
    const int offset = static_cast<int>(model.positions.size());
    const int uvOffset = static_cast<int>(model.texCoords.size());
    const unsigned material = mesh.mMaterialIndex;
    const unsigned channel = uvChannels[material];
    const bool textured = model.materials[material].texture && mesh.HasTextureCoords(channel);
    for (unsigned v = 0; v < mesh.mNumVertices; ++v) {
      const auto &p = mesh.mVertices[v];
      if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
        error = "The model contains invalid vertex positions.";
        return {};
      }
      model.positions.push_back({p.x, p.y, p.z});
      if (textured) {
        const auto &uv = mesh.mTextureCoords[channel][v];
        model.texCoords.push_back({uv.x, uv.y});
      }
    }
    for (unsigned f = 0; f < mesh.mNumFaces; ++f) {
      const aiFace &face = mesh.mFaces[f];
      if (face.mNumIndices != 3)
        continue;
      const int a = face.mIndices[0], b = face.mIndices[1], c = face.mIndices[2];
      ImportedModel::Face triangle{offset + a, offset + b, offset + c, static_cast<int>(material)};
      if (textured)
        triangle.uv = {uvOffset + a, uvOffset + b, uvOffset + c};
      model.faces.push_back(triangle);
    }
  }
  if (model.faces.empty()) {
    error = "The file contains no renderable triangles.";
    return {};
  }
  return model;
}
