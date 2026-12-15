#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "ModelImport.h"
#include "imgui.h"
#include "stb_image_write.h"
#include "tinyfiledialogs.h"
#include <MiniFB.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>
#include <tuple>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#else
#include <pwd.h>
#include <unistd.h>
#endif

#ifdef _OPENMP
#include <omp.h>
#endif

// важные константы
const int WIDTH = 1280;
const int HEIGHT = 960;
constexpr float pi = 3.1415926535f;
float FOV_degrees = 90.0f;

const float ambient = 0.3f;
int specularExponent = 128;

// изменяемые глобальные переменные
// float multiplier = 0.5f; бывшие костыли, оставляю на память в честь моего
// float step = 0.5f;       позора
float light_power = 1.0f;
int dot_wireframe_color = 0x000000;
int dot_horizon_color = 0xCFCFCF;
int background_color = 0xFFFFFF;
int bulb_color = 0xFFE297;
int floor_shadow_color = 0x505050;
// градусы для матриц вращения

struct Triangle {
  int v1, v2, v3;
  int material = -1;
  std::array<int, 3> uv = {-1, -1, -1};
};

struct Vector3D {
  float x, y, z;
  float light = 0.0f;
  float inv_w = 0.0f;

  float lsx = 0.0f, lsy = 0.0f, lsz = 1.0f;

  Vector3D operator+(const Vector3D &other) const {
    return Vector3D{x + other.x, y + other.y, z + other.z};
  }

  Vector3D operator-(const Vector3D &other) const {
    return Vector3D{x - other.x, y - other.y, z - other.z};
  }

  float length() const { return std::sqrt(x * x + y * y + z * z); }

  Vector3D cross_product(const Vector3D &other) const {
    return Vector3D{y * other.z - z * other.y, z * other.x - x * other.z,
                    x * other.y - y * other.x};
  }

  Vector3D operator*(float scalar) const {
    return Vector3D{x * scalar, y * scalar, z * scalar};
  }

  Vector3D normalize() const {
    float len = length();
    if (len < 1e-8f) {
      return Vector3D{0.0f, 0.0f, 0.0f};
    }
    return Vector3D{x / len, y / len, z / len};
    // return Vector3D{0, 0, 0};
  }

  float cosine(const Vector3D &other) const {
    return x * other.x + y * other.y + z * other.z;
  }
};

struct Vector4 {
  float x, y, z, w;
};

struct Line {
  Vector3D start;
  Vector3D end;
};

struct Edge {
  int v1, v2;
};

// задаем структуру матрицы
struct Matrix_3x3 {
  float m[9];

  Vector3D operator*(const Vector3D &v) const {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z,
            m[3] * v.x + m[4] * v.y + m[5] * v.z,
            m[6] * v.x + m[7] * v.y + m[8] * v.z};
  }
};

struct Matrix_4x4 {
  float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

  Matrix_4x4 operator*(const Matrix_4x4 &other) const {
    Matrix_4x4 result;
    for (int row = 0; row < 4; ++row) {
      for (int col = 0; col < 4; ++col) {
        float sum = 0.0f;
        for (int i = 0; i < 4; ++i) {
          sum += this->m[row * 4 + i] * other.m[i * 4 + col];
        }
        result.m[row * 4 + col] = sum;
      }
    }
    return result;
  }

  Vector3D operator*(const Vector3D &v) const {
    float x_out = m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3];
    float y_out = m[4] * v.x + m[5] * v.y + m[6] * v.z + m[7];
    float z_out = m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11];
    float w_out = m[12] * v.x + m[13] * v.y + m[14] * v.z + m[15];

    if (w_out != 0.0f && w_out != 1.0f) {
      float invW = 1 / w_out; // считаем 1 раз для эффективности
      return Vector3D{x_out * invW, y_out * invW, z_out * invW, 0.0f, invW};
    }
    return Vector3D{x_out, y_out, z_out, 0.0f, 1.0f};
  }

  Matrix_3x3 normal_matrix() const {
    float a = m[0], b = m[1], c = m[2];
    float d = m[4], e = m[5], f = m[6];
    float g = m[8], h = m[9], i = m[10];

    Matrix_3x3 result{{e * i - f * h, f * g - d * i, d * h - e * g,
                       c * h - b * i, a * i - c * g, b * g - a * h,
                       b * f - c * e, c * d - a * f, a * e - b * d}};
    float det = a * result.m[0] + b * result.m[1] + c * result.m[2];
    if (std::abs(det) < 1e-8f)
      return {};

    float invDet = 1.0f / det;
    for (float &cofactor : result.m)
      cofactor *= invDet;
    return result;
  }

  Matrix_4x4 rotationTranspose() const {
    return {m[0], m[4], m[8], 0, m[1], m[5], m[9], 0,
            m[2], m[6], m[10], 0, 0, 0, 0, 1};
  }

  Vector4 multVec4(const Vector3D &v) const {
    return Vector4{m[0] * v.x + m[1] * v.y + m[2] * v.z + m[3],
                   m[4] * v.x + m[5] * v.y + m[6] * v.z + m[7],
                   m[8] * v.x + m[9] * v.y + m[10] * v.z + m[11],
                   m[12] * v.x + m[13] * v.y + m[14] * v.z + m[15]};
  }

  static Matrix_4x4 RotationX(float a) {
    float c = std::cos(a), s = std::sin(a);
    return Matrix_4x4{1, 0, 0, 0, 0, c, -s, 0, 0, s, c, 0, 0, 0, 0, 1};
  }

  static Matrix_4x4 RotationY(float a) {
    float c = std::cos(a), s = std::sin(a);
    return Matrix_4x4{c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1};
  }

  static Matrix_4x4 RotationZ(float a) {
    float c = std::cos(a), s = std::sin(a);
    return Matrix_4x4{c, -s, 0, 0, s, c, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  }
};

// злоебучий структ для хекса (сделано для смены освещения на грани)
struct Color {
  int r = 0, g = 0, b = 0;

  static Color FromHex(int hex) {
    int r_ret = (hex >> 16) & 0xFF;
    int g_ret = (hex >> 8) & 0xFF;
    int b_ret = hex & 0xFF;
    return Color{r_ret, g_ret, b_ret};
  }

  Color Saturate(float change) const {
    return Color{(int)(r * change), (int)(g * change), (int)(b * change)};
  }

  int ToHex() { return (r << 16) | (g << 8) | (b); }

  void ToFloat3(float out[3]) const {
    out[0] = r / 255.0f;
    out[1] = g / 255.0f;
    out[2] = b / 255.0f;
  }

  static Color FromFloat3(const float in[3]) {
    return Color{(int)(in[0] * 255.0f), (int)(in[1] * 255.0f),
                 (int)(in[2] * 255.0f)};
  }
};

int getSunColor(float power) {

  float t = std::clamp((power - 0.2f) / (2.5f - 0.2f), 0.0f, 1.0f);

  Color dim = Color::FromHex(0xFF7028);
  Color bright = Color::FromHex(0xFFF4CE);

  Color result{(int)(dim.r + (bright.r - dim.r) * t),
               (int)(dim.g + (bright.g - dim.g) * t),
               (int)(dim.b + (bright.b - dim.b) * t)};

  return result.ToHex();
}

struct Mesh {
  std::vector<Vector3D> vertices;
  std::vector<TexCoord> texCoords;
  std::vector<SurfaceMaterial> materials;
  std::vector<Triangle> faces;
  std::vector<Vector3D> faceNormals;
  std::vector<Vector3D> vertexNormals;
  std::vector<Edge> edges;
  Vector3D minBounds{}, maxBounds{};

  void computeNormals() {
    if (!vertices.empty()) {
      minBounds = maxBounds = vertices.front();
      for (const auto &v : vertices) {
        minBounds = {std::min(minBounds.x, v.x), std::min(minBounds.y, v.y),
                     std::min(minBounds.z, v.z)};
        maxBounds = {std::max(maxBounds.x, v.x), std::max(maxBounds.y, v.y),
                     std::max(maxBounds.z, v.z)};
      }
    }
    faceNormals.clear();
    vertexNormals.assign(vertices.size(), Vector3D{0.0f, 0.0f, 0.0f});

    for (const auto &t : faces) {
      Vector3D edge1 = vertices[t.v2] - vertices[t.v1];
      Vector3D edge2 = vertices[t.v3] - vertices[t.v1];
      Vector3D normal = edge1.cross_product(edge2).normalize();
      faceNormals.push_back(normal);

      vertexNormals[t.v1] = vertexNormals[t.v1] + normal;
      vertexNormals[t.v2] = vertexNormals[t.v2] + normal;
      vertexNormals[t.v3] = vertexNormals[t.v3] + normal;
    }
    for (auto &vn : vertexNormals) {
      vn = vn.normalize();
    }
  }

  void computeEdges(float flatCosThreshold = 0.96f) {
    edges.clear();
    struct TempEdge {
      int a, b, triIdx;
    };
    std::vector<TempEdge> allEdges;
    allEdges.reserve(faces.size() * 3);

    for (int i = 0; i < faces.size(); i++) {
      int v[3] = {faces[i].v1, faces[i].v2, faces[i].v3};
      for (int k = 0; k < 3; k++) {
        int a = v[k];
        int b = v[(k + 1) % 3];
        if (a > b)
          std::swap(a, b);
        allEdges.push_back({a, b, i});
      }
    }

    std::sort(allEdges.begin(), allEdges.end(),
              [](const TempEdge &x, const TempEdge &y) {
                return (x.a != y.a) ? (x.a < y.a) : (x.b < y.b);
              });

    for (size_t i = 0; i < allEdges.size();) {
      if (i + 1 < allEdges.size() && allEdges[i].a == allEdges[i + 1].a &&
          allEdges[i].b == allEdges[i + 1].b) {
        const Vector3D &n1 = faceNormals[allEdges[i].triIdx];
        const Vector3D &n2 = faceNormals[allEdges[i + 1].triIdx];

        if (n1.cosine(n2) < flatCosThreshold) {
          edges.push_back({allEdges[i].a, allEdges[i].b});
        }
        i += 2;
      } else {
        edges.push_back({allEdges[i].a, allEdges[i].b});
        i++;
      }
    }
  }
};

class SceneObject { // вводим ООП! это для любого объекта на сцене

private:
  std::string name;
  Vector3D scale{1, 1, 1};
  Vector3D position{0, 0, 0};
  std::shared_ptr<Mesh> mesh;
  int color;
  bool overrideMaterialColor = false;
  bool isLight = false;
  std::string type = "custom";
  std::filesystem::path sourcePath;
  Vector3D rotation{0, 0, 0}; // X, Y, Z. pitch/yaw/roll

  Vector3D scaledMeshCenter() const {
    const Vector3D center = (mesh->minBounds + mesh->maxBounds) * 0.5f;
    return {scale.x * center.x, scale.y * center.y, scale.z * center.z};
  }

  void keepAboveGround() {
    if (!mesh || mesh->vertices.empty())
      return;

    const Matrix_4x4 model = getModelMatrix();
    float lowestY = (model * mesh->vertices.front()).y;
    for (const auto &vertex : mesh->vertices)
      lowestY = std::min(lowestY, (model * vertex).y);

    if (lowestY < 0.0f) {
      const float clearance = std::max(1e-5f, std::abs(lowestY) * 1e-6f);
      position.y += clearance - lowestY;
    }
  }

public:
  SceneObject(std::string objectName, std::shared_ptr<Mesh> objectMesh,
              Vector3D objectSize = {1, 1, 1}, int objectColor = 0x00AEFF)
      : name(std::move(objectName)), scale(objectSize),
        mesh(std::move(objectMesh)), color(objectColor) {
    keepAboveGround();
  }

  Matrix_4x4 getOrientation() const {
    return Matrix_4x4::RotationY(rotation.y) *
           Matrix_4x4::RotationX(rotation.x) *
           Matrix_4x4::RotationZ(rotation.z);
  }

  void setOrientation(const Matrix_4x4 &r) {
    // обратно в углы, порядок тот же: Y-X-Z
    const float cosX = std::hypot(r.m[4], r.m[5]);
    rotation.x = std::atan2(-r.m[6], cosX);
    rotation.y = cosX > 1e-6f ? std::atan2(r.m[2], r.m[10])
                             : std::atan2(-r.m[8], r.m[0]);
    rotation.z = cosX > 1e-6f ? std::atan2(r.m[4], r.m[5]) : 0.0f;
    keepAboveGround();
  }

  void setRotation(Vector3D value) {
    rotation = value;
    keepAboveGround();
  }

  Vector3D getCenter() const { return position + scaledMeshCenter(); }

  Matrix_4x4 getModelMatrix() const {
    Matrix_4x4 model = getOrientation();
    const Vector3D pivot = scaledMeshCenter();
    const Vector3D translation = position + pivot - model * pivot;
    for (int row = 0; row < 3; ++row) {
      model.m[row * 4] *= scale.x;
      model.m[row * 4 + 1] *= scale.y;
      model.m[row * 4 + 2] *= scale.z;
    }
    model.m[3] = translation.x;
    model.m[7] = translation.y;
    model.m[11] = translation.z;
    return model;
  }

  SceneObject &setPosition(Vector3D pos) {
    position = pos;
    keepAboveGround();
    return *this;
  }
  SceneObject &setSize(float w, float h, float d) {
    scale = {w, h, d};
    keepAboveGround();
    return *this;
  }
  SceneObject &setSize(float s) {
    scale = {s, s, s};
    keepAboveGround();
    return *this;
  }

  SceneObject &setLight(bool val) {
    isLight = val;
    if (val && type == "custom")
      type = "sphere";
    return *this;
  }
  SceneObject &setType(std::string value) {
    type = std::move(value);
    return *this;
  }
  SceneObject &setSourcePath(std::filesystem::path value) {
    sourcePath = std::move(value);
    return *this;
  }
  const std::string &getType() const { return type; }
  const std::filesystem::path &getSourcePath() const { return sourcePath; }
  bool hasColorOverride() const { return overrideMaterialColor; }
  bool getIsLight() const { return isLight; }
  SceneObject &setColor(int newColor) {
    color = newColor;
    overrideMaterialColor = true;
    return *this;
  }

  SceneObject &setName(std::string newName) {
    name = newName;
    return *this;
  }

  const std::string &getName() const { return name; }
  const Mesh &getMesh() const { return *mesh; }
  int getColor() const { return color; }
  const SurfaceMaterial *getFaceMaterial(const Triangle &face) const {
    return face.material >= 0 ? &mesh->materials[face.material] : nullptr;
  }
  int getFaceColor(const SurfaceMaterial *material) const {
    return !overrideMaterialColor && material && material->color >= 0 ? material->color : color;
  }
  bool usesMaterialColor() const { return !overrideMaterialColor; }
  Vector3D getPosition() const { return position; }
  Vector3D getScale() const { return scale; }
  Vector3D getRotation() const { return rotation; }

  static SceneObject CreateBox(const std::string &name, float w, float h,
                               float d, int color = 0x00AEFF) {
    static std::shared_ptr<Mesh> unitBox = nullptr;
    if (!unitBox) {
      unitBox = std::make_shared<Mesh>();

      unitBox->vertices = {{-0.5f, 0.0f, 0.5f},  {0.5f, 0.0f, 0.5f},
                           {0.5f, 1.0f, 0.5f},   {-0.5f, 1.0f, 0.5f},
                           {-0.5f, 0.0f, -0.5f}, {0.5f, 0.0f, -0.5f},
                           {0.5f, 1.0f, -0.5f},  {-0.5f, 1.0f, -0.5f}};

      unitBox->faces = {{0, 1, 2}, {0, 2, 3}, {5, 4, 7}, {5, 7, 6},
                        {4, 0, 3}, {4, 3, 7}, {1, 5, 6}, {1, 6, 2},
                        {3, 2, 6}, {3, 6, 7}, {4, 5, 1}, {4, 1, 0}};

      unitBox->computeNormals();
      unitBox->computeEdges();
    }

    return SceneObject(name, unitBox, {w, h, d}, color).setType("box");
  }
  static SceneObject CreateCube(const std::string &name, float size,
                                int color = 0x00AEFF) {
    return CreateBox(name, size, size, size, color).setType("cube");
  }

  static SceneObject CreateSphere(const std::string &name, float radius,
                                  int color = 0xFFE297) {
    static std::shared_ptr<Mesh> unitSphere = nullptr;

    if (!unitSphere) {
      unitSphere = std::make_shared<Mesh>();

      const int stacks = 16;
      const int sectors = 32;

      for (int i = 0; i <= stacks; i++) {
        float phi = pi * i / stacks;

        for (int j = 0; j <= sectors; j++) {
          float theta = 2.0f * pi * j / sectors;

          unitSphere->vertices.push_back({std::sin(phi) * std::cos(theta),
                                          std::cos(phi),
                                          std::sin(phi) * std::sin(theta)});
        }
      }

      for (int i = 0; i < stacks; i++) {
        for (int j = 0; j < sectors; j++) {

          int v1 = i * (sectors + 1) + j;
          int v2 = v1 + sectors + 1;

          if (i != 0) {
            unitSphere->faces.push_back({v1, v1 + 1, v2});
          }

          if (i != stacks - 1) {
            unitSphere->faces.push_back({v1 + 1, v2 + 1, v2});
          }
        }
      }

      unitSphere->computeNormals();
    }
    return SceneObject(name, unitSphere, {radius, radius, radius}, color).setType("sphere");
  }

  static SceneObject CreatePyramid(const std::string &name, float baseSize,
                                   float height, int color = 0xF7B731) {
    static std::shared_ptr<Mesh> unitPyramid = nullptr;

    if (!unitPyramid) {
      unitPyramid = std::make_shared<Mesh>();

      unitPyramid->vertices = {{-0.5f, 0.0f, 0.5f},
                               {0.5f, 0.0f, 0.5f},
                               {0.5f, 0.0f, -0.5f},
                               {-0.5f, 0.0f, -0.5f},
                               {0.0f, 1.0f, 0.0f}};

      unitPyramid->faces = {{0, 1, 4}, {1, 2, 4}, {2, 3, 4},
                            {3, 0, 4}, {3, 2, 1}, {3, 1, 0}};

      unitPyramid->computeNormals();
      unitPyramid->computeEdges();
    }

    return SceneObject(name, unitPyramid, {baseSize, height, baseSize}, color).setType("pyramid");
  }

  static SceneObject CreateCylinder(const std::string &name, float radius,
                                    float height, int color = 0xA55EEA) {
    static std::shared_ptr<Mesh> unitCylinder = nullptr;
    if (!unitCylinder) {
      unitCylinder = std::make_shared<Mesh>();
      const int sectors = 32;

      for (int ring = 0; ring < 2; ring++) {
        float y = (float)ring;
        for (int j = 0; j < sectors; j++) {
          float theta = 2.0f * pi * j / sectors;
          unitCylinder->vertices.push_back(
              {0.5f * std::cos(theta), y, 0.5f * std::sin(theta)});
        }
      }

      int bottomCenterIdx = (int)unitCylinder->vertices.size();
      unitCylinder->vertices.push_back({0.0f, 0.0f, 0.0f});
      int topCenterIdx = (int)unitCylinder->vertices.size();
      unitCylinder->vertices.push_back({0.0f, 1.0f, 0.0f});

      for (int j = 0; j < sectors; j++) {
        int next = (j + 1) % sectors;
        int b0 = j, b1 = next;
        int t0 = sectors + j, t1 = sectors + next;

        unitCylinder->faces.push_back({b0, t0, t1});
        unitCylinder->faces.push_back({b0, t1, b1});

        unitCylinder->faces.push_back({topCenterIdx, t1, t0});
        unitCylinder->faces.push_back({bottomCenterIdx, b0, b1});
      }

      unitCylinder->computeNormals();
      unitCylinder->computeEdges();
    }

    return SceneObject(name, unitCylinder,
                       {radius * 2.0f, height, radius * 2.0f}, color).setType("cylinder");
  }

  static SceneObject LoadModel(const std::string &name,
                               const std::filesystem::path &filepath,
                               std::string &error, float scale = 1.0f,
                               int color = 0xFFFFFF) {
    auto mesh = std::make_shared<Mesh>();
    auto imported = importModel(filepath, error);
    mesh->vertices.reserve(imported.positions.size());
    mesh->faces.reserve(imported.faces.size());
    for (const auto &p : imported.positions)
      mesh->vertices.push_back({p[0], p[1], p[2]});
    for (const auto &face : imported.faces)
      mesh->faces.push_back({face.a, face.b, face.c, face.material, face.uv});
    mesh->texCoords = std::move(imported.texCoords);
    mesh->materials = std::move(imported.materials);

    if (!mesh->vertices.empty()) {
      const auto &first = imported.positions.front();
      std::array<double, 3> lo{first[0], first[1], first[2]}, hi = lo;
      for (const auto &p : imported.positions) {
        for (int axis = 0; axis < 3; ++axis) {
          lo[axis] = std::min(lo[axis], static_cast<double>(p[axis]));
          hi[axis] = std::max(hi[axis], static_cast<double>(p[axis]));
        }
      }
      const double extent = std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]});
      const double norm = extent > 1e-6 ? 1.0 / extent : 1.0;
      const double centerX = (lo[0] + hi[0]) * 0.5, centerZ = (lo[2] + hi[2]) * 0.5;
      for (auto &v : mesh->vertices) {
        v.x = (v.x - centerX) * norm;
        v.y = (v.y - lo[1]) * norm;
        v.z = (v.z - centerZ) * norm;
      }
      mesh->computeNormals();
      mesh->computeEdges();
    }
    return SceneObject(name, mesh, {scale, scale, scale}, color)
        .setType("model").setSourcePath(filepath);
  }

  static SceneObject ParseOBJ(const std::string &name, const std::string &filepath,
                              float scale = 1.0f, int color = 0xFFFFFF) {
    std::string error;
    auto object = LoadModel(name, std::filesystem::u8path(filepath), error, scale, color);
    if (!error.empty())
      std::cerr << "Failed to import " << filepath << ": " << error << '\n';
    return object;
  }

};

class Camera {
private:
  Vector3D target{0, 1, 0};
  float aspect_ratio = (float)WIDTH / (float)HEIGHT;
  float f_far = 1000.0f;
  float n_near = 0.01f;

public:
  float yaw = 0.0f;
  float pitch = 0.4f;
  float distance = 10.0f;
  Vector3D getPos() const {
    float cosPitch = std::cos(pitch);
    return Vector3D{target.x + distance * cosPitch * std::sin(yaw),
                    target.y + distance * std::sin(pitch),
                    target.z + distance * cosPitch * std::cos(yaw)};
  }

  Matrix_4x4 getViewMatrix(Vector3D pos) const {
    Vector3D worldUp{0.0f, 1.0f, 0.0f};

    Vector3D forward = (target - pos).normalize();
    Vector3D right = forward.cross_product(worldUp).normalize();
    Vector3D up = right.cross_product(forward);

    return Matrix_4x4{right.x,    right.y,    right.z,    -right.cosine(pos),
                      up.x,       up.y,       up.z,       -up.cosine(pos),
                      -forward.x, -forward.y, -forward.z, forward.cosine(pos),
                      0.0f,       0.0f,       0.0f,       1.0f};
  }

  Matrix_4x4 getProjMatrix() const {
    float fovRad = FOV_degrees * pi / 180.0f;
    float halfFOVtan = std::tan(fovRad / 2.0f);
    return Matrix_4x4{1.0f / (aspect_ratio * halfFOVtan),
                      0.0f,
                      0.0f,
                      0.0f,
                      0.0f,
                      1.0f / halfFOVtan,
                      0.0f,
                      0.0f,
                      0.0f,
                      0.0f,
                      (f_far + n_near) / (n_near - f_far),
                      (2.0f * f_far * n_near) / (n_near - f_far),
                      0.0f,
                      0.0f,
                      -1.0f,
                      0.0f};
  }

};

struct Light {
  float yaw = 0.8f;
  float pitch = 0.9f;
  float distance = 12.0f;
  float power = 1.0f;

  Vector3D getPos() const {
    float cosPitch = std::cos(pitch);
    return Vector3D{distance * cosPitch * std::sin(yaw),
                    distance * std::sin(pitch),
                    distance * cosPitch * std::cos(yaw)};
  }
};

struct SceneContext {
  Camera camera;
  Light light;
  bool shadowMapDirty = true;
  bool sceneColorDirty = false;

  bool showUI = true;
  bool showGrid = true;
  bool showOutlines = true;

  static void onMouseMove(struct mfb_window *window, int x, int y) {
    const unsigned width = mfb_get_window_width(window);
    const unsigned height = mfb_get_window_height(window);
    if (width && height)
      ImGui::GetIO().AddMousePosEvent((float)x * WIDTH / width,
                                      (float)y * HEIGHT / height);
  }

  static void onMouseButton(struct mfb_window *window, mfb_mouse_button button,
                            mfb_key_mod mod, bool isPressed) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, (mod & MFB_KB_MOD_CONTROL) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (mod & MFB_KB_MOD_SHIFT) != 0);
    if (button >= MFB_MOUSE_LEFT && button <= MFB_MOUSE_MIDDLE) {
      onMouseMove(window, mfb_get_mouse_x(window), mfb_get_mouse_y(window));
      io.AddMouseButtonEvent(button - MFB_MOUSE_LEFT, isPressed);
    }
  }

  static void onFocus(struct mfb_window *, bool active) {
    ImGui::GetIO().AddFocusEvent(active);
  }

  static void onMouseScroll(struct mfb_window *, mfb_key_mod,
                            float deltaX, float deltaY) {
    ImGui::GetIO().AddMouseWheelEvent(deltaX, deltaY);
  }

  static void readkeys(struct mfb_window *window, mfb_key key, mfb_key_mod mod,
                       bool isPressed) {
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiMod_Ctrl, (mod & MFB_KB_MOD_CONTROL) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (mod & MFB_KB_MOD_SHIFT) != 0);
    io.AddKeyEvent(ImGuiMod_Alt, (mod & MFB_KB_MOD_ALT) != 0);
    io.AddKeyEvent(ImGuiMod_Super, (mod & MFB_KB_MOD_SUPER) != 0);
    ImGuiKey imguiKey = ImGuiKey_None;
    switch (key) {
    case KB_KEY_LEFT: imguiKey = ImGuiKey_LeftArrow; break;
    case KB_KEY_RIGHT: imguiKey = ImGuiKey_RightArrow; break;
    case KB_KEY_UP: imguiKey = ImGuiKey_UpArrow; break;
    case KB_KEY_DOWN: imguiKey = ImGuiKey_DownArrow; break;
    case KB_KEY_BACKSPACE: imguiKey = ImGuiKey_Backspace; break;
    case KB_KEY_DELETE: imguiKey = ImGuiKey_Delete; break;
    case KB_KEY_ENTER: imguiKey = ImGuiKey_Enter; break;
    case KB_KEY_KP_ENTER: imguiKey = ImGuiKey_KeypadEnter; break;
    case KB_KEY_HOME: imguiKey = ImGuiKey_Home; break;
    case KB_KEY_END: imguiKey = ImGuiKey_End; break;
    case KB_KEY_ESCAPE: imguiKey = ImGuiKey_Escape; break;
    case KB_KEY_A: imguiKey = ImGuiKey_A; break;
    case KB_KEY_C: imguiKey = ImGuiKey_C; break;
    case KB_KEY_V: imguiKey = ImGuiKey_V; break;
    case KB_KEY_X: imguiKey = ImGuiKey_X; break;
    case KB_KEY_Y: imguiKey = ImGuiKey_Y; break;
    case KB_KEY_Z: imguiKey = ImGuiKey_Z; break;
    default: break;
    }
    if (imguiKey != ImGuiKey_None)
      io.AddKeyEvent(imguiKey, isPressed);

    auto *ctx = static_cast<SceneContext *>(mfb_get_user_data(window));
    if (!ctx || !isPressed || io.WantCaptureKeyboard)
      return;

    float move_step = 0.5f;
    float angle_step = 5.0f * pi / 180.0f;

    switch (key) {
    // Управление камерой (Стрелки и +/-)
    case KB_KEY_DOWN:
      ctx->camera.pitch = std::max(0.05f, ctx->camera.pitch - angle_step);
      break;
    case KB_KEY_UP:
      ctx->camera.pitch = std::min(1.5f, ctx->camera.pitch + angle_step);
      break;
    case KB_KEY_LEFT:
      ctx->camera.yaw -= angle_step;
      break;
    case KB_KEY_RIGHT:
      ctx->camera.yaw += angle_step;
      break;
    case KB_KEY_EQUAL:
      ctx->camera.distance = std::max(2.0f, ctx->camera.distance - move_step);
      break;
    case KB_KEY_MINUS:
      ctx->camera.distance += move_step;
      break;
    case KB_KEY_H:
      ctx->showUI = !ctx->showUI;
      break;
    default:
      break;
    }
  }
  static void onCharInput(struct mfb_window *window, unsigned int charCode) {
    ImGui::GetIO().AddInputCharacter(charCode);
  }
};

// тыкнули мышкой — проверяем коробку, потом треугольники
struct EditorView {
  Vector3D eye;
  Matrix_4x4 view, projection, viewProjection;
  Vector3D right, up, back;

  explicit EditorView(const Camera &camera)
      : eye(camera.getPos()), view(camera.getViewMatrix(eye)),
        projection(camera.getProjMatrix()), viewProjection(projection * view),
        right{view.m[0], view.m[1], view.m[2]},
        up{view.m[4], view.m[5], view.m[6]},
        back{view.m[8], view.m[9], view.m[10]} {}

  Vector3D ray(ImVec2 mouse) const {
    return right * ((2.0f * mouse.x / WIDTH - 1.0f) / projection.m[0]) +
           up * ((1.0f - 2.0f * mouse.y / HEIGHT) / projection.m[5]) - back;
  }

  bool project(Vector3D point, ImVec2 &screen) const {
    const Vector4 clip = viewProjection.multVec4(point);
    // тот же ближний отсев, что и при отрисовке
    if (clip.w < 1.0f / 1.5f || clip.z > clip.w)
      return false;
    screen = {(1.0f + clip.x / clip.w) * WIDTH * 0.5f,
              (1.0f - clip.y / clip.w) * HEIGHT * 0.5f};
    return true;
  }
};

bool rayHitsBounds(Vector3D origin, Vector3D ray, const Mesh &mesh,
                   float nearest) {
  const float p[] = {origin.x, origin.y, origin.z};
  const float d[] = {ray.x, ray.y, ray.z};
  const float lo[] = {mesh.minBounds.x, mesh.minBounds.y, mesh.minBounds.z};
  const float hi[] = {mesh.maxBounds.x, mesh.maxBounds.y, mesh.maxBounds.z};
  float first = 0.0f;
  for (int i = 0; i < 3; ++i) {
    if (std::abs(d[i]) < 1e-8f) {
      if (p[i] < lo[i] || p[i] > hi[i])
        return false;
      continue;
    }
    float a = (lo[i] - p[i]) / d[i], b = (hi[i] - p[i]) / d[i];
    if (a > b)
      std::swap(a, b);
    first = std::max(first, a);
    nearest = std::min(nearest, b);
    if (first > nearest)
      return false;
  }
  return true;
}

int pickObject(const std::vector<SceneObject> &scene, const EditorView &view,
               ImVec2 mouse) {
  const Vector3D ray = view.ray(mouse);
  float nearest = 1000.0f; // глубина относительно камеры
  int hit = -1;
  for (int i = 0; i < (int)scene.size(); ++i) {
    const auto &obj = scene[i];
    const Mesh &mesh = obj.getMesh();
    const Matrix_4x4 inverseRotation = obj.getOrientation().rotationTranspose();
    const Vector3D scale = obj.getScale();
    if (scale.x == 0.0f || scale.y == 0.0f || scale.z == 0.0f)
      continue;
    const auto toLocal = [&](Vector3D v) -> Vector3D {
      const Vector3D q = inverseRotation * v;
      return {q.x / scale.x, q.y / scale.y, q.z / scale.z};
    };
    const Vector3D meshCenter = (mesh.minBounds + mesh.maxBounds) * 0.5f;
    const Vector3D origin = toLocal(view.eye - obj.getCenter()) + meshCenter;
    const Vector3D dir = toLocal(ray);
    if (!rayHitsBounds(origin, dir, mesh, nearest))
      continue;
    for (const Triangle &tri : mesh.faces) {
      const Vector3D a = mesh.vertices[tri.v1];
      const Vector3D e1 = mesh.vertices[tri.v2] - a;
      const Vector3D e2 = mesh.vertices[tri.v3] - a;
      const Vector3D p = dir.cross_product(e2);
      const float det = e1.cosine(p);
      if (det <= 0.0f) // задние грани всё равно не рисуем
        continue;
      const Vector3D fromA = origin - a;
      const float u = fromA.cosine(p);
      if (u < 0.0f || u > det)
        continue;
      const Vector3D q = fromA.cross_product(e1);
      const float v = dir.cosine(q);
      if (v < 0.0f || u + v > det)
        continue;
      const float depth = e2.cosine(q) / det;
      if (depth >= 1.0f / 1.5f && depth < nearest) {
        nearest = depth;
        hit = i;
      }
    }
  }
  return hit;
}

constexpr Vector3D editorAxes[] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
constexpr ImU32 axisColors[] = {IM_COL32(235, 64, 75, 255),
                                IM_COL32(53, 172, 71, 255),
                                IM_COL32(60, 124, 242, 255)};

Matrix_4x4 axisRotation(int axis, float angle) {
  if (axis == 0)
    return Matrix_4x4::RotationX(angle);
  if (axis == 1)
    return Matrix_4x4::RotationY(angle);
  return Matrix_4x4::RotationZ(angle);
}

struct Gizmo {
  static constexpr int segments = 32;
  ImVec2 center{};
  ImVec2 points[3][segments + 1];
  bool visible[3]{};
  bool rotate;
  float size = 0.0f;

  Gizmo(const EditorView &view, Vector3D pivot, bool rotation) : rotate(rotation) {
    if (!view.project(pivot, center))
      return;
    size = 72.0f * (view.eye - pivot).cosine(view.back) /
           (HEIGHT * 0.5f * view.projection.m[5]);
    // круг считаем один раз на все три оси
    static const auto circle = [] {
      std::array<ImVec2, segments> samples;
      for (int i = 0; i < segments; ++i) {
        const float angle = i * (2.0f * pi / segments);
        samples[i] = {std::cos(angle), std::sin(angle)};
      }
      return samples;
    }();
    for (int axis = 0; axis < 3; ++axis) {
      if (rotate) {
        const auto u = editorAxes[(axis + 1) % 3] * size;
        const auto v = editorAxes[(axis + 2) % 3] * size;
        visible[axis] = true;
        for (int i = 0; i < segments && visible[axis]; ++i)
          visible[axis] = view.project(pivot + u * circle[i].x + v * circle[i].y,
                                       points[axis][i]);
        if (visible[axis])
          points[axis][segments] = points[axis][0];
      } else if (view.project(pivot + editorAxes[axis] * size, points[axis][1])) {
        const ImVec2 tip = points[axis][1];
        const float dx = tip.x - center.x, dy = tip.y - center.y;
        const float length = std::hypot(dx, dy);
        if (length >= 14.0f) {
          points[axis][0] = {center.x + 8.0f * dx / length,
                             center.y + 8.0f * dy / length};
          visible[axis] = true;
        }
      }
    }
  }

  int hit(ImVec2 mouse, ImVec2 *tangent = nullptr) const {
    int axis = -1;
    float best = 7.0f * 7.0f;
    for (int a = 0; a < 3; ++a) {
      if (!visible[a])
        continue;
      for (int i = 0; i < (rotate ? segments : 1); ++i) {
        const ImVec2 p = points[a][i], q = points[a][i + 1];
        const float dx = q.x - p.x, dy = q.y - p.y;
        const float length2 = dx * dx + dy * dy;
        if (length2 < 1e-4f)
          continue;
        const float t = std::clamp(((mouse.x - p.x) * dx + (mouse.y - p.y) * dy) /
                                       length2, 0.0f, 1.0f);
        const float x = mouse.x - p.x - dx * t, y = mouse.y - p.y - dy * t;
        if (x * x + y * y < best) {
          best = x * x + y * y;
          axis = a;
          if (tangent) {
            const float invLength = 1.0f / std::sqrt(length2);
            *tangent = {dx * invLength, dy * invLength};
          }
        }
      }
    }
    return axis;
  }

  void draw(ImDrawList *drawList, int highlight) const {
    for (int axis = 0; axis < 3; ++axis) {
      if (!visible[axis])
        continue;
      const auto color = axis == highlight ? IM_COL32(255, 170, 28, 255) : axisColors[axis];
      if (rotate) {
        drawList->AddPolyline(points[axis], segments, color, ImDrawFlags_Closed, 2.5f);
      } else {
        const ImVec2 start = points[axis][0], tip = points[axis][1];
        const float dx = tip.x - center.x, dy = tip.y - center.y;
        const float k = 10.0f / std::hypot(dx, dy);
        const ImVec2 base{tip.x - dx * k, tip.y - dy * k};
        drawList->AddLine(start, base, color, 2.5f);
        drawList->AddTriangleFilled(tip, {base.x - dy * k * 0.45f, base.y + dx * k * 0.45f},
                                    {base.x + dy * k * 0.45f, base.y - dx * k * 0.45f}, color);
        const char label[] = {"XYZ"[axis], '\0'};
        drawList->AddText({tip.x + dx * k * 1.2f - 4.0f, tip.y + dy * k * 1.2f - 7.0f},
                          color, label);
      }
    }
  }
};

struct SceneEditor {
  std::vector<int> selected;
  bool rotate = false;
  bool uniformScale = true;

  int active() const { return selected.empty() ? -1 : selected.back(); }
  bool contains(int i) const {
    return std::find(selected.begin(), selected.end(), i) != selected.end();
  }
  bool editable(const std::vector<SceneObject> &scene) const {
    return active() >= 0 && !scene[active()].getIsLight();
  }
  void select(int index, bool toggle, const std::vector<SceneObject> &scene) {
    if (toggle && index >= 0 && scene[index].getIsLight() && editable(scene))
      return;
    if (!toggle || index < 0) {
      selected.clear();
      if (index >= 0)
        selected.push_back(index);
    } else {
      auto it = std::find(selected.begin(), selected.end(), index);
      if (it != selected.end()) {
        selected.erase(it);
      } else {
        if (!editable(scene))
          selected.clear();
        selected.push_back(index);
      }
    }
  }
  void translate(std::vector<SceneObject> &scene, Vector3D delta) const {
    for (int i : selected)
      scene[i].setPosition(scene[i].getPosition() + delta);
  }
  void applyRotation(std::vector<SceneObject> &scene, const Matrix_4x4 &delta,
                     int except = -1) const {
    for (int i : selected)
      if (i != except)
        scene[i].setOrientation(delta * scene[i].getOrientation());
  }

  void draw(const std::vector<SceneObject> &scene, const EditorView &view) const {
    if (!editable(scene))
      return;
    auto *drawList = ImGui::GetBackgroundDrawList();
    for (int i : selected) {
      ImVec2 point;
      if (view.project(scene[i].getCenter(), point))
        drawList->AddCircleFilled(point, i == active() ? 4.0f : 3.0f,
                                  IM_COL32(255, 155, 24, 255), 10);
    }
    const Gizmo gizmo(view, scene[active()].getCenter(), rotate);
    const int hover = ImGui::GetIO().WantCaptureMouse ? -1 : gizmo.hit(ImGui::GetMousePos());
    gizmo.draw(drawList, dragging ? dragAxis : hover);
  }

  bool interacting() const { return gesture != None; }
  void update(std::vector<SceneObject> &scene, SceneContext &ctx, bool focused);

private:
  // зажали мышку — тащим до отпускания, даже поверх менюшки
  enum Gesture { None, Transform, Background, Orbit };
  Gesture gesture = None;
  int dragAxis = -1;
  int orbitButton = 0;
  int collapseTo = -1;
  bool dragging = false;
  ImVec2 pressMouse{}, lastMouse{}, dragTangent{};
  float worldPerPixel = 0.0f;
  Vector3D planeRight{}, planeUp{}, ringCenter{};
  bool useRingPlane = false;
};

// ребром к камере плоскость чудит, тогда тащим по касательной
bool ringDirection(const EditorView &view, ImVec2 mouse, Vector3D center,
                   Vector3D axis, Vector3D &direction) {
  const Vector3D ray = view.ray(mouse);
  const float angle = ray.cosine(axis);
  if (std::abs(angle) < 0.1f)
    return false;
  const float depth = (center - view.eye).cosine(axis) / angle;
  if (depth <= 0.0f)
    return false;
  direction = (view.eye - center + ray * depth).normalize();
  return direction.cosine(direction) > 0.5f;
}

void SceneEditor::update(std::vector<SceneObject> &scene, SceneContext &ctx,
                         bool focused) {
  const ImGuiIO &io = ImGui::GetIO();
  const ImVec2 mouse = io.MousePos;
  if (!focused || (!ctx.showUI && gesture == Transform)) {
    gesture = None;
    dragging = false;
    return;
  }
  if (!interacting() && !(ctx.showUI && io.WantCaptureMouse)) {
    ctx.camera.distance = std::clamp(ctx.camera.distance - io.MouseWheel * 0.75f,
                                     2.0f, 50.0f);
    if (ImGui::IsMouseClicked(1) || ImGui::IsMouseClicked(2)) {
      gesture = Orbit;
      orbitButton = ImGui::IsMouseClicked(1) ? 1 : 2;
    } else if (ImGui::IsMouseClicked(0)) {
      orbitButton = 0;
      gesture = Background;
      if (ctx.showUI) {
        const EditorView view(ctx.camera);
        dragAxis = -1;
        collapseTo = -1;
        if (!io.KeyCtrl && editable(scene)) {
          const Gizmo gizmo(view, scene[active()].getCenter(), rotate);
          dragAxis = gizmo.hit(mouse, &dragTangent);
          if (dragAxis >= 0) {
            gesture = Transform;
            if (rotate) {
              ringCenter = scene[active()].getCenter();
              Vector3D direction;
              useRingPlane = ringDirection(view, mouse, ringCenter,
                                           editorAxes[dragAxis], direction);
            } else {
              const auto tip = gizmo.points[dragAxis][1];
              worldPerPixel = gizmo.size / std::hypot(tip.x - gizmo.center.x,
                                                       tip.y - gizmo.center.y);
            }
          }
        }
        if (dragAxis < 0) {
          const int hit = pickObject(scene, view, mouse);
          if (io.KeyCtrl) {
            if (hit >= 0)
              select(hit, true, scene);
            gesture = None;
          } else if (hit >= 0) {
            if (!contains(hit)) {
              select(hit, false, scene);
            } else if (selected.size() > 1) {
              collapseTo = hit;
              const auto it = std::find(selected.begin(), selected.end(), hit);
              std::rotate(it, it + 1, selected.end());
            }
            if (editable(scene)) {
              gesture = Transform;
              const float depth = (view.eye - scene[active()].getCenter()).cosine(view.back);
              worldPerPixel = depth / (HEIGHT * 0.5f * view.projection.m[5]);
              planeRight = view.right;
              planeUp = view.up;
            } else {
              gesture = None;
            }
          }
        }
      }
    }
    pressMouse = lastMouse = mouse;
    dragging = false;
  }
  if (!interacting())
    return;
  if (!ImGui::IsMouseDown(orbitButton)) {
    if (ctx.showUI && !dragging && (gesture == Background || (gesture == Transform && collapseTo >= 0)))
      select(gesture == Background ? -1 : collapseTo, false, scene);
    gesture = None;
    dragging = false;
    return;
  }
  if (!ImGui::IsMousePosValid(&mouse))
    return;
  if (!dragging && std::hypot(mouse.x - pressMouse.x, mouse.y - pressMouse.y) < 3.0f)
    return;
  dragging = true;
  const ImVec2 previous = lastMouse;
  const float dx = mouse.x - previous.x, dy = mouse.y - previous.y;
  lastMouse = mouse;
  if (dx == 0.0f && dy == 0.0f)
    return;
  if (gesture != Transform) {
    ctx.camera.yaw -= dx * 0.005f;
    ctx.camera.pitch = std::clamp(ctx.camera.pitch + dy * 0.005f, 0.05f, 1.5f);
    return;
  }
  const float fine = io.KeyShift ? 0.1f : 1.0f;
  if (dragAxis < 0) {
    translate(scene, (planeRight * dx - planeUp * dy) * (worldPerPixel * fine));
  } else if (rotate) {
    float angle = (dx * dragTangent.x + dy * dragTangent.y) / 72.0f;
    if (useRingPlane) {
      const EditorView view(ctx.camera);
      const Vector3D axis = editorAxes[dragAxis];
      Vector3D from, to;
      if (!ringDirection(view, previous, ringCenter, axis, from) ||
          !ringDirection(view, mouse, ringCenter, axis, to))
        return;
      angle = std::atan2(axis.cosine(from.cross_product(to)), from.cosine(to));
    }
    if (angle == 0.0f)
      return;
    applyRotation(scene, axisRotation(dragAxis, angle * fine));
  } else {
    const float along = (dx * dragTangent.x + dy * dragTangent.y) * fine;
    if (along == 0.0f)
      return;
    translate(scene, editorAxes[dragAxis] * (along * worldPerPixel));
  }
  ctx.shadowMapDirty = true;
}

std::vector<int> left_x(HEIGHT, 99999);
std::vector<int> right_x(HEIGHT, -99999);
std::vector<float> left_light(HEIGHT, 0.0f);
std::vector<float> right_light(HEIGHT, 0.0f);
std::vector<float> left_z(HEIGHT, 1.0f);
std::vector<float> right_z(HEIGHT, 1.0f);
std::vector<float> left_inv_w(HEIGHT, 1.0f);
std::vector<float> right_inv_w(HEIGHT, 1.0f);

std::vector<float> left_lsx(HEIGHT, 0.0f);
std::vector<float> right_lsx(HEIGHT, 0.0f);
std::vector<float> left_lsy(HEIGHT, 0.0f);
std::vector<float> right_lsy(HEIGHT, 0.0f);
std::vector<float> left_lsz(HEIGHT, 1.0f);
std::vector<float> right_lsz(HEIGHT, 1.0f);

const int SHADOW_MAP_SIZE = 1024;
std::vector<float> shadow_map(SHADOW_MAP_SIZE *SHADOW_MAP_SIZE, 1.0e9f);

const float LIGHT_HALF_EXTENT = 13.0f;

template <typename Work>
void render_range(int first, int last, int jobs, const Work &work) {
#ifdef _OPENMP
  if (jobs >= 2) {
    const int workers = std::min({jobs, omp_get_max_threads(), 4});
    if (workers >= 2) {
#pragma omp parallel for schedule(static) num_threads(workers)
      for (int i = first; i < last; ++i)
        work(i);
      return;
    }
  }
#else
  (void)jobs;
#endif
  for (int i = first; i < last; ++i)
    work(i);
}

// применим алгоритм брезенхема для отрисовки границ
void draw_line(const Vector3D *dot1, const Vector3D *dot2,
               std::vector<int> &buffer, std::vector<float> &z_buffer,
               int color, bool useZTest = true) {

  int x0 = (int)((dot1->x + 1.0f) * 0.5f * WIDTH);
  int y0 = (int)((1.0f - dot1->y) * 0.5f * HEIGHT);

  int x1 = (int)((dot2->x + 1.0f) * 0.5f * WIDTH);
  int y1 = (int)((1.0f - dot2->y) * 0.5f * HEIGHT);

  if (std::max(x0, x1) < 0 || std::min(x0, x1) >= WIDTH ||
      std::max(y0, y1) < 0 || std::min(y0, y1) >= HEIGHT)
    return;

  int dx = std::abs(x1 - x0);
  int dy = std::abs(y1 - y0);
  int sx = (x0 < x1) ? 1 : -1;
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx - dy;

  const bool x_major = dx >= dy;
  const int major_start = x_major ? x0 : y0;
  const int major_sign = x_major ? sx : sy;
  const int major_limit = x_major ? WIDTH : HEIGHT;
  const int total_steps = std::max(dx, dy);
  int step = std::max(0, major_sign > 0 ? -major_start
                                        : major_start - (major_limit - 1));
  const int last_step =
      std::min(total_steps,
               major_sign > 0 ? major_limit - 1 - major_start : major_start);
  if (step > last_step)
    return;

  if (step > 0) {
    const int minor = std::min(dx, dy);
    const int minor_steps =
        (static_cast<long long>(step) * minor + (total_steps - 1) / 2) /
        total_steps;
    const int x_steps = x_major ? step : minor_steps;
    const int y_steps = x_major ? minor_steps : step;
    x0 += sx * x_steps;
    y0 += sy * y_steps;
    err += static_cast<long long>(y_steps) * dx -
           static_cast<long long>(x_steps) * dy;
  }

  while (true) {

    if ((unsigned int)x0 < WIDTH &&
        (unsigned int)y0 < HEIGHT) { // шотаем минусовые координаты через uint
      int idx = x0 + y0 * WIDTH;
      if (!useZTest) {
        buffer[idx] = color;
      } else {
        float t = (total_steps > 0) ? (step / (float)total_steps) : 0.0f;
        float z = dot1->z + (dot2->z - dot1->z) * t;

        if (z - 0.00002f <= z_buffer[idx]) {
          buffer[idx] = color;
        }
      }
    }

    if (step == last_step) {
      break;
    }

    int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x0 += sx;
    }
    if (e2 < dx) {
      err += dx;
      y0 += sy;
    }
    step++;
  }
}

void draw_line_3d(const Vector3D &world1, const Vector3D &world2,
                  const Matrix_4x4 &viewProj, std::vector<int> &buffer,
                  std::vector<float> &z_buffer, int color,
                  bool useZTest = true) {
  const float nearPlane = 0.01f;
  Vector4 p1 = viewProj.multVec4(world1);
  Vector4 p2 = viewProj.multVec4(world2);

  if (p1.w < nearPlane && p2.w < nearPlane)
    return;

  if (p1.w < nearPlane) {
    float t = (nearPlane - p1.w) / (p2.w - p1.w);
    p1.x += t * (p2.x - p1.x);
    p1.y += t * (p2.y - p1.y);
    p1.z += t * (p2.z - p1.z);
    p1.w = nearPlane;
  } else if (p2.w < nearPlane) {
    float t = (nearPlane - p2.w) / (p1.w - p2.w);
    p2.x += t * (p1.x - p2.x);
    p2.y += t * (p1.y - p2.y);
    p2.z += t * (p1.z - p2.z);
    p2.w = nearPlane;
  }

  Vector3D ndc1{p1.x / p1.w, p1.y / p1.w, p1.z / p1.w};
  Vector3D ndc2{p2.x / p2.w, p2.y / p2.w, p2.z / p2.w};

  draw_line(&ndc1, &ndc2, buffer, z_buffer, color, useZTest);
}

Matrix_4x4 getLightViewProj(const Vector3D &lightPos, float halfExtent) {
  Vector3D dir = (Vector3D{0, 0, 0} - lightPos).normalize();
  Vector3D worldUp{0, 1, 0};

  if (std::abs(dir.y) > 0.999f)
    worldUp = {0, 0, 1};

  Vector3D right = dir.cross_product(worldUp).normalize();
  Vector3D up = right.cross_product(dir);

  Matrix_4x4 view{right.x, right.y, right.z, -right.cosine(lightPos),
                  up.x,    up.y,    up.z,    -up.cosine(lightPos),
                  -dir.x,  -dir.y,  -dir.z,  dir.cosine(lightPos),
                  0,       0,       0,       1};

  float n = 0.1f, f = 40.0f;

  Matrix_4x4 proj{1.0f / halfExtent,
                  0,
                  0,
                  0,
                  0,
                  1.0f / halfExtent,
                  0,
                  0,
                  0,
                  0,
                  -1.0f / (f - n),
                  -n / (f - n),
                  0,
                  0,
                  0,
                  1.0f};

  return proj * view;
}

void rasterize_shadow_triangle(const Vector3D *a, const Vector3D *b,
                               const Vector3D *c) {

  float x1 = (a->x + 1.0f) * 0.5f * SHADOW_MAP_SIZE;
  float y1 = (1.0f - a->y) * 0.5f * SHADOW_MAP_SIZE;

  float x2 = (b->x + 1.0f) * 0.5f * SHADOW_MAP_SIZE;
  float y2 = (1.0f - b->y) * 0.5f * SHADOW_MAP_SIZE;

  float x3 = (c->x + 1.0f) * 0.5f * SHADOW_MAP_SIZE;
  float y3 = (1.0f - c->y) * 0.5f * SHADOW_MAP_SIZE;

  float area = (x2 - x1) * (y3 - y1) - (y2 - y1) * (x3 - x1);

  if (std::abs(area) < 1e-8f)
    return;
  const float inv_area = 1.0f / area;

  int minX = std::max(0, (int)std::floor(std::min({x1, x2, x3})));

  int maxX =
      std::min(SHADOW_MAP_SIZE - 1, (int)std::ceil(std::max({x1, x2, x3})) - 1);

  int minY = std::max(0, (int)std::floor(std::min({y1, y2, y3})));

  int maxY =
      std::min(SHADOW_MAP_SIZE - 1, (int)std::ceil(std::max({y1, y2, y3})) - 1);

  if (minX > maxX || minY > maxY)
    return;

  const int rows = maxY - minY + 1;
  const int jobs = std::min(rows / 16, rows * (maxX - minX + 1) / 32768);
  render_range(minY, maxY + 1, jobs, [&](int y) {
    for (int x = minX; x <= maxX; x++) {

      float px = x + 0.5f;
      float py = y + 0.5f;

      float w1 = ((x2 - px) * (y3 - py) - (y2 - py) * (x3 - px)) * inv_area;

      float w2 = ((x3 - px) * (y1 - py) - (y3 - py) * (x1 - px)) * inv_area;

      float w3 = 1.0f - w1 - w2;

      const float epsilon = -1e-6f;

      if (w1 < epsilon || w2 < epsilon || w3 < epsilon)
        continue;

      float z = w1 * a->z + w2 * b->z + w3 * c->z;

      if (!std::isfinite(z) || z < 0.0f)
        continue;

      int index = y * SHADOW_MAP_SIZE + x;

      if (z < shadow_map[index]) {
        shadow_map[index] = z;
      }
    }
  });
}

// применим алгоритм брезенхема для анализа где закрашивать
template <bool useShadowMap>
void analyze_line(const Vector3D *dot1, const Vector3D *dot2) {
  int x0 = (int)((dot1->x + 1.0f) * 0.5f * WIDTH);
  int y0 = (int)((1.0f - dot1->y) * 0.5f * HEIGHT);

  int x1 = (int)((dot2->x + 1.0f) * 0.5f * WIDTH);
  int y1 = (int)((1.0f - dot2->y) * 0.5f * HEIGHT);

  int dx = std::abs(x1 - x0);
  int dy = std::abs(y1 - y0);
  int sx = (x0 < x1) ? 1 : -1;
  int sy = (y0 < y1) ? 1 : -1;
  int err = dx - dy;

  // будем считать свет по процентам
  int y_total_steps = std::abs(y1 - y0);
  int y_count = 0;
  const float inv_steps = y_total_steps > 0 ? 1.0f / y_total_steps : 0.0f;
  const float w1 = dot1->inv_w, w2 = dot2->inv_w;
  const float l1 = dot1->light * w1, dl = dot2->light * w2 - l1;
  const float lx1 = dot1->lsx * w1, dlx = dot2->lsx * w2 - lx1;
  const float ly1 = dot1->lsy * w1, dly = dot2->lsy * w2 - ly1;
  const float lz1 = dot1->lsz * w1, dlz = dot2->lsz * w2 - lz1;

  while (true) {
    if ((unsigned int)y0 < HEIGHT) {
      float t = y_count * inv_steps;
      float current_light = l1 + dl * t;
      float current_z = dot1->z + (dot2->z - dot1->z) * t;
      float current_inv_w = w1 + (w2 - w1) * t;

      if (x0 < left_x[y0]) {
        left_x[y0] = x0;
        left_z[y0] = current_z;

        if constexpr (useShadowMap) {
          left_light[y0] = current_light;
          left_inv_w[y0] = current_inv_w;
          left_lsx[y0] = lx1 + dlx * t;
          left_lsy[y0] = ly1 + dly * t;
          left_lsz[y0] = lz1 + dlz * t;
        }
      }
      if (x0 > right_x[y0]) {
        right_x[y0] = x0;
        right_z[y0] = current_z;

        if constexpr (useShadowMap) {
          right_light[y0] = current_light;
          right_inv_w[y0] = current_inv_w;
          right_lsx[y0] = lx1 + dlx * t;
          right_lsy[y0] = ly1 + dly * t;
          right_lsz[y0] = lz1 + dlz * t;
        }
      }
    }

    if (x0 == x1 && y0 == y1) {
      break;
    }

    int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x0 += sx;
    }
    if (e2 < dx) {
      err += dx;
      y0 += sy;
      y_count++;
    }
  }
}

// не самая сложная логика закраски полигонов
// пояснение алгоритма: брезенхем на данном у отмечает начало и конец х
// идя сверху вниз он для каждого у пишет начальный х, меняя его при
// необходимости, и пишет конечный у переводим координаты в пиксели на экране и
// проходим по полученным координатам
template <bool useShadowMap>
void fill_triangle(const Vector3D *d1, const Vector3D *d2, const Vector3D *d3,
                   std::vector<int> &buffer, std::vector<float> &z_buffer,
                   int color, float shadowBias = 0.0f,
                   const SurfaceMaterial *texture = nullptr,
                   const std::array<TexCoord, 3> &uv = {}) {

  int screen_y1 = (int)((1.0f - d1->y) * 0.5f * HEIGHT);
  int screen_y2 = (int)((1.0f - d2->y) * 0.5f * HEIGHT);
  int screen_y3 = (int)((1.0f - d3->y) * 0.5f * HEIGHT);

  int screen_x1 = (int)((d1->x + 1.0f) * 0.5f * WIDTH);
  int screen_x2 = (int)((d2->x + 1.0f) * 0.5f * WIDTH);
  int screen_x3 = (int)((d3->x + 1.0f) * 0.5f * WIDTH);

  int min_x = std::max(0, std::min({screen_x1, screen_x2, screen_x3}));
  int max_x = std::min(WIDTH - 1, std::max({screen_x1, screen_x2, screen_x3}));
  int min_y = std::max(0, std::min({screen_y1, screen_y2, screen_y3}));
  int max_y = std::min(HEIGHT - 1, std::max({screen_y1, screen_y2, screen_y3}));
  if (min_x > max_x || min_y > max_y)
    return;

  std::fill(left_x.begin() + min_y, left_x.begin() + max_y + 1, 99999);
  std::fill(right_x.begin() + min_y, right_x.begin() + max_y + 1, -99999);
  analyze_line<useShadowMap>(d1, d2);
  analyze_line<useShadowMap>(d1, d3);
  analyze_line<useShadowMap>(d2, d3);

  const Color baseColor = Color::FromHex(color);

  std::array<float, 3> texOrigin{}, texDx{}, texDy{};
  if constexpr (useShadowMap) {
    if (texture) {
      const float x2 = (d2->x - d1->x) * WIDTH * 0.5f;
      const float x3 = (d3->x - d1->x) * WIDTH * 0.5f;
      const float y2 = (d1->y - d2->y) * HEIGHT * 0.5f;
      const float y3 = (d1->y - d3->y) * HEIGHT * 0.5f;
      const float area = x2 * y3 - x3 * y2;
      if (std::abs(area) < 1e-6f) {
        texture = nullptr;
      } else {
        const float originX = (1.0f + d1->x) * WIDTH * 0.5f;
        const float originY = (1.0f - d1->y) * HEIGHT * 0.5f;
        const Vector3D *verts[] = {d1, d2, d3};
        const float invArea = 1.0f / area;
        for (int k = 0; k < 3; ++k) {
          float values[3];
          for (int i = 0; i < 3; ++i)
            values[i] = verts[i]->inv_w * (k == 0 ? uv[i].u : k == 1 ? uv[i].v : 1.0f);
          const float b = values[1] - values[0], c = values[2] - values[0];
          texDx[k] = (b * y3 - c * y2) * invArea;
          texDy[k] = (x2 * c - x3 * b) * invArea;
          texOrigin[k] = values[0] - originX * texDx[k] - originY * texDy[k];
        }
      }
    }
  }

  const int rows = max_y - min_y + 1;
  const int pixels_per_job = useShadowMap ? 32768 : 131072;
  const int jobs = std::min(rows / 16, rows * (max_x - min_x + 1) / pixels_per_job);
  render_range(min_y, max_y + 1, jobs, [&](int y) {
    int x_start = left_x[y];
    int x_end = right_x[y];

    if (x_start > x_end || x_start == 99999)
      return;

    int render_start = std::max(0, x_start);
    int render_end = std::min(WIDTH - 1, x_end);
    if (render_start > render_end)
      return;

    float inv_width = 1.0f / std::max(1, x_end - x_start);
    if constexpr (!useShadowMap) {
      const float offset = render_start - x_start;
      const float dz = (right_z[y] - left_z[y]) * inv_width;
      float z = left_z[y] + dz * offset;
      const int row = y * WIDTH;
      for (int i = row + render_start; i <= row + render_end; ++i, z += dz) {
        if (z < z_buffer[i]) {
          z_buffer[i] = z;
          buffer[i] = color;
        }
      }
      return;
    }

    float light_delta = (right_light[y] - left_light[y]) * inv_width;
    float z_delta = (right_z[y] - left_z[y]) * inv_width;
    float inv_w_delta = (right_inv_w[y] - left_inv_w[y]) * inv_width;

    float offset = render_start - x_start;
    float current_z = left_z[y] + z_delta * offset;
    float current_inv_w = left_inv_w[y] + inv_w_delta * offset;
    float current_light = left_light[y] + light_delta * offset;

    float lsx_delta = 0.0f, lsy_delta = 0.0f, lsz_delta = 0.0f;
    float cur_lsx = 0.0f, cur_lsy = 0.0f, cur_lsz = 0.0f;
    if constexpr (useShadowMap) {
      lsx_delta = (right_lsx[y] - left_lsx[y]) * inv_width;
      lsy_delta = (right_lsy[y] - left_lsy[y]) * inv_width;
      lsz_delta = (right_lsz[y] - left_lsz[y]) * inv_width;
      cur_lsx = left_lsx[y] + lsx_delta * offset;
      cur_lsy = left_lsy[y] + lsy_delta * offset;
      cur_lsz = left_lsz[y] + lsz_delta * offset;
    }

    std::array<float, 3> texRow{};
    if (texture) {
      for (int k = 0; k < 3; ++k)
        texRow[k] = texOrigin[k] + y * texDy[k];
    }
    int row_offset = y * WIDTH;
    for (int x = render_start; x <= render_end; x++) {
      int idx = row_offset + x;

      if (current_z < z_buffer[idx]) {
        z_buffer[idx] = current_z;

        const float w = 1.0f / current_inv_w;
        float shadow_factor = 1.0f;
        if constexpr (useShadowMap) {
          float wx = cur_lsx * w;
          float wy = cur_lsy * w;
          float wz = cur_lsz * w;

          if (wx >= 1.0f && wy >= 1.0f && wx < SHADOW_MAP_SIZE - 1 &&
              wy < SHADOW_MAP_SIZE - 1 && wz > 0.0f) {
            int center_x = static_cast<int>(wx);
            int center_y = static_cast<int>(wy);
            int occluded = 0;
            for (int dy = -1; dy <= 1; dy++) {
              const float *samples = shadow_map.data() +
                                     (center_y + dy) * SHADOW_MAP_SIZE +
                                     center_x;
              occluded += (wz > samples[-1] + shadowBias);
              occluded += (wz > samples[0] + shadowBias);
              occluded += (wz > samples[1] + shadowBias);
            }
            shadow_factor = 1.0f - (0.35f / 9.0f) * occluded;
          }
        }

        float l = std::clamp(current_light * w, 0.1f, 1.0f) * shadow_factor;
        Color albedo = baseColor;
        if (texture) {
          const float q = texRow[2] + x * texDx[2];
          if (q > 0.0f) {
            const float invQ = 1.0f / q;
            const auto texel = Color::FromHex(texture->sample(
                (texRow[0] + x * texDx[0]) * invQ,
                (texRow[1] + x * texDx[1]) * invQ));
            albedo = {baseColor.r * texel.r / 255, baseColor.g * texel.g / 255,
                      baseColor.b * texel.b / 255};
          }
        }
        buffer[idx] = albedo.Saturate(l).ToHex();
      }
      current_light += light_delta;
      current_z += z_delta;
      current_inv_w += inv_w_delta;

      if constexpr (useShadowMap) {
        cur_lsx += lsx_delta;
        cur_lsy += lsy_delta;
        cur_lsz += lsz_delta;
      }
    }
  });
}

std::vector<Line> createGrid(int halfSize = 10, float step = 1.0f) {
  std::vector<Line> lines;
  float limit = halfSize * step;

  for (int i = -halfSize; i <= halfSize; i++) {
    float coord = i * step;

    lines.push_back({{coord, 0.0f, -limit}, {coord, 0.0f, limit}});
    lines.push_back({{-limit, 0.0f, coord}, {limit, 0.0f, coord}});
  }
  return lines;
}

Vector3D projectShadowPoint(const Vector3D &V, const Vector3D &L) {

  const float FLOOR_Y = 0.002f;
  const float MAX_SHADOW = 20.0f;

  float denom = L.y - V.y;

  if (!std::isfinite(denom) || denom <= 1e-3f) {
    return {V.x, FLOOR_Y, V.z};
  }

  float t = L.y / denom;

  if (!std::isfinite(t) || t < 0.0f) {
    return {V.x, FLOOR_Y, V.z};
  }

  Vector3D result{L.x + t * (V.x - L.x), FLOOR_Y, L.z + t * (V.z - L.z)};

  float dx = result.x - V.x;
  float dz = result.z - V.z;

  float len = std::sqrt(dx * dx + dz * dz);

  if (len > MAX_SHADOW) {
    float scale = MAX_SHADOW / len;

    result.x = V.x + dx * scale;
    result.z = V.z + dz * scale;
  }

  return result;
}

int blendUiPixel(int dst, unsigned src, int alpha) {
  const int inv = 255 - alpha;
  const unsigned rb = (src & 0xFF00FFu) * alpha + (dst & 0xFF00FFu) * inv;
  const unsigned g = (src & 0xFF00u) * alpha + (dst & 0xFF00u) * inv;
  const unsigned n = rb + ((rb >> 8) & 0xFF00FFu) + 0x010001u;
  return ((n >> 8) & 0xFF00FFu) | (((g + (g >> 8) + 0x100u) >> 8) & 0xFF00u);
}

// okay then, lets dance!
void renderImGuiToBuffer(ImDrawData *draw_data, std::vector<int> &buffer,
                         const unsigned char *font_pixels, int font_w,
                         int font_h, ImVec2 white_uv) {
  if (!draw_data)
    return;

  for (int n = 0; n < draw_data->CmdListsCount; n++) {
    const ImDrawList *cmd_list = draw_data->CmdLists[n];
    const ImDrawVert *vtx_buffer = cmd_list->VtxBuffer.Data;
    const ImDrawIdx *idx_buffer = cmd_list->IdxBuffer.Data;

    for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; cmd_i++) {
      const ImDrawCmd &pcmd = cmd_list->CmdBuffer[cmd_i];

      int clip_min_x = std::max(0, (int)pcmd.ClipRect.x);
      int clip_min_y = std::max(0, (int)pcmd.ClipRect.y);
      int clip_max_x = std::min(WIDTH, (int)pcmd.ClipRect.z);
      int clip_max_y = std::min(HEIGHT, (int)pcmd.ClipRect.w);

      for (unsigned int i = 0; i < pcmd.ElemCount; i += 3) {
        const ImDrawVert &v0 = vtx_buffer[idx_buffer[pcmd.IdxOffset + i]];
        const ImDrawVert &v1 = vtx_buffer[idx_buffer[pcmd.IdxOffset + i + 1]];
        const ImDrawVert &v2 = vtx_buffer[idx_buffer[pcmd.IdxOffset + i + 2]];

        int min_x =
            std::max(clip_min_x,
                     (int)std::floor(std::min({v0.pos.x, v1.pos.x, v2.pos.x})));
        int max_x =
            std::min(clip_max_x - 1,
                     (int)std::ceil(std::max({v0.pos.x, v1.pos.x, v2.pos.x})));
        int min_y =
            std::max(clip_min_y,
                     (int)std::floor(std::min({v0.pos.y, v1.pos.y, v2.pos.y})));
        int max_y =
            std::min(clip_max_y - 1,
                     (int)std::ceil(std::max({v0.pos.y, v1.pos.y, v2.pos.y})));

        float area = (v1.pos.x - v0.pos.x) * (v2.pos.y - v0.pos.y) -
                     (v1.pos.y - v0.pos.y) * (v2.pos.x - v0.pos.x);
        if (std::abs(area) < 1e-5f)
          continue;
        float inv_area = 1.0f / area;
        const float dx0 = (v1.pos.y - v2.pos.y) * inv_area;
        const float dx1 = (v2.pos.y - v0.pos.y) * inv_area;
        const float dx2 = (v0.pos.y - v1.pos.y) * inv_area;
        // сплошная заливка: зачем тут вообще лазить в атлас?
        if (v0.col == v1.col && v0.col == v2.col &&
            v0.uv.x == white_uv.x && v0.uv.y == white_uv.y &&
            v1.uv.x == white_uv.x && v1.uv.y == white_uv.y &&
            v2.uv.x == white_uv.x && v2.uv.y == white_uv.y) {
          const unsigned src = ((v0.col & 0xFFu) << 16) | (v0.col & 0xFF00u) |
                               ((v0.col >> 16) & 0xFFu);
          const int alpha = v0.col >> 24;
          if (!alpha)
            continue;
          for (int y = min_y; y <= max_y; ++y) {
            const float px = min_x + 0.5f, py = y + 0.5f;
            float w0 = ((v1.pos.x - px) * (v2.pos.y - py) -
                        (v1.pos.y - py) * (v2.pos.x - px)) * inv_area;
            float w1 = ((v2.pos.x - px) * (v0.pos.y - py) -
                        (v2.pos.y - py) * (v0.pos.x - px)) * inv_area;
            float w2 = 1.0f - w0 - w1;
            int *row = buffer.data() + y * WIDTH;
            for (int x = min_x; x <= max_x; ++x) {
              if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f)
                row[x] = alpha == 255 ? src : blendUiPixel(row[x], src, alpha);
              w0 += dx0;
              w1 += dx1;
              w2 += dx2;
            }
          }
          continue;
        }
        const float du0 = dx0 * v0.uv.x + dx1 * v1.uv.x + dx2 * v2.uv.x;
        const float du1 = dx0 * v0.uv.y + dx1 * v1.uv.y + dx2 * v2.uv.y;
        const float du2 = dx0 * ((v0.col >> 0) & 0xFF) +
                          dx1 * ((v1.col >> 0) & 0xFF) +
                          dx2 * ((v2.col >> 0) & 0xFF);
        const float du3 = dx0 * ((v0.col >> 8) & 0xFF) +
                          dx1 * ((v1.col >> 8) & 0xFF) +
                          dx2 * ((v2.col >> 8) & 0xFF);
        const float du4 = dx0 * ((v0.col >> 16) & 0xFF) +
                          dx1 * ((v1.col >> 16) & 0xFF) +
                          dx2 * ((v2.col >> 16) & 0xFF);
        const float du5 = dx0 * ((v0.col >> 24) & 0xFF) +
                          dx1 * ((v1.col >> 24) & 0xFF) +
                          dx2 * ((v2.col >> 24) & 0xFF);

        for (int y = min_y; y <= max_y; y++) {
          const float py = y + 0.5f;
          const float px = min_x + 0.5f;
          float w0 = ((v1.pos.x - px) * (v2.pos.y - py) -
                      (v1.pos.y - py) * (v2.pos.x - px)) * inv_area;
          float w1 = ((v2.pos.x - px) * (v0.pos.y - py) -
                      (v2.pos.y - py) * (v0.pos.x - px)) * inv_area;
          float w2 = 1.0f - w0 - w1;
          float u = w0 * v0.uv.x + w1 * v1.uv.x + w2 * v2.uv.x;
          float v = w0 * v0.uv.y + w1 * v1.uv.y + w2 * v2.uv.y;
          float cr = w0 * ((v0.col >> 0) & 0xFF) +
                     w1 * ((v1.col >> 0) & 0xFF) +
                     w2 * ((v2.col >> 0) & 0xFF);
          float cg = w0 * ((v0.col >> 8) & 0xFF) +
                     w1 * ((v1.col >> 8) & 0xFF) +
                     w2 * ((v2.col >> 8) & 0xFF);
          float cb = w0 * ((v0.col >> 16) & 0xFF) +
                     w1 * ((v1.col >> 16) & 0xFF) +
                     w2 * ((v2.col >> 16) & 0xFF);
          float ca = w0 * ((v0.col >> 24) & 0xFF) +
                     w1 * ((v1.col >> 24) & 0xFF) +
                     w2 * ((v2.col >> 24) & 0xFF);
          int row_offset = y * WIDTH;
          for (int x = min_x; x <= max_x; x++) {
            if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
              int tx = std::clamp((int)(u * font_w), 0, font_w - 1);
              int ty = std::clamp((int)(v * font_h), 0, font_h - 1);
              const unsigned char *tex = font_pixels + (ty * font_w + tx) * 4;
              int alpha = (int)(ca * tex[3] / 255.0f);
              if (alpha > 0) {
                int idx = row_offset + x;
                int dst = buffer[idx];
                int sr = (int)(cr * tex[0] / 255.0f);
                int sg = (int)(cg * tex[1] / 255.0f);
                int sb = (int)(cb * tex[2] / 255.0f);
                int inv_alpha = 255 - alpha;
                int r = (sr * alpha + ((dst >> 16) & 0xFF) * inv_alpha) / 255;
                int g = (sg * alpha + ((dst >> 8) & 0xFF) * inv_alpha) / 255;
                int b = (sb * alpha + (dst & 0xFF) * inv_alpha) / 255;
                buffer[idx] = (r << 16) | (g << 8) | b;
              }
            }
            w0 += dx0;
            w1 += dx1;
            w2 += dx2;
            u += du0;
            v += du1;
            cr += du2;
            cg += du3;
            cb += du4;
            ca += du5;
          }
        }
      }
    }
  }
}

namespace fs = std::filesystem;

fs::path picturesFolder() {
#ifdef _WIN32
  PWSTR path = nullptr;
  const HRESULT result = SHGetKnownFolderPath(FOLDERID_Pictures,
                                             KF_FLAG_DONT_VERIFY, nullptr, &path);
  fs::path pictures;
  if (SUCCEEDED(result) && path)
    pictures = path;
  CoTaskMemFree(path);
  return pictures;
#else
  const char *homeEnv = std::getenv("HOME");
  fs::path home = homeEnv ? homeEnv : "";
  if (!home.is_absolute()) {
    const auto *user = getpwuid(getuid());
    home = user && user->pw_dir ? user->pw_dir : "";
  }
  if (!home.is_absolute())
    return {};
#ifndef __APPLE__
  // читаем XDG как текст, никаких фокусов с запуском шелла
  const char *configEnv = std::getenv("XDG_CONFIG_HOME");
  fs::path config = configEnv ? configEnv : "";
  if (!config.is_absolute())
    config = home / ".config";
  std::ifstream dirs(config / "user-dirs.dirs");
  constexpr char key[] = "XDG_PICTURES_DIR=\"";
  std::string line;
  while (std::getline(dirs, line)) {
    const auto start = line.find_first_not_of(" \t");
    if (start == std::string::npos || line.compare(start, sizeof(key) - 1, key) != 0)
      continue;
    size_t i = start + sizeof(key) - 1;
    const bool relative = line.compare(i, 6, "$HOME/") == 0;
    if (relative)
      i += 6;
    std::string value;
    while (i < line.size() && line[i] != '"') {
      if (line[i] == '\\' && i + 1 < line.size())
        ++i;
      value += line[i++];
    }
    if (i == line.size() || value.empty())
      continue;
    const fs::path path(value);
    if (relative && !path.is_absolute())
      return home / path;
    if (!relative && path.is_absolute() && path != home)
      return path;
  }
#endif
  return home / "Pictures";
#endif
}

// genuinely why
std::string getTimestampFilename() {
  auto now = std::chrono::system_clock::now();
  std::time_t now_c = std::chrono::system_clock::to_time_t(now);
  std::tm tm_buf{};

#ifdef _WIN32
  localtime_s(&tm_buf, &now_c);
#else
  localtime_r(&now_c, &tm_buf);
#endif
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                      now.time_since_epoch()).count() % 1000;
  std::ostringstream oss;
  oss << "render_" << std::put_time(&tm_buf, "%Y%m%d_%H%M%S") << '_'
      << std::setfill('0') << std::setw(3) << ms;
  return oss.str();
}

bool saveScene(const fs::path &path, const std::vector<SceneObject> &scene,
               const SceneContext &ctx, std::string &error) {
  std::ofstream out(path);
  if (!out) {
    error = "Could not open scene file for writing: " + path.u8string();
    return false;
  }
  out << "PUSHADOW 1\n" << std::setprecision(9)
      << ctx.light.yaw << ' ' << ctx.light.pitch << ' ' << ctx.light.distance << ' '
      << ctx.light.power << ' ' << ctx.camera.yaw << ' ' << ctx.camera.pitch << ' '
      << ctx.camera.distance << ' ' << FOV_degrees << ' ' << background_color << ' '
      << ctx.showGrid << ' ' << ctx.showOutlines << '\n' << scene.size() << '\n';
  for (const auto &obj : scene) {
    const auto p = obj.getPosition(), s = obj.getScale(), r = obj.getRotation();
    out << std::quoted(obj.getType()) << ' ' << std::quoted(obj.getName()) << ' '
        << std::quoted(obj.getSourcePath().u8string()) << ' '
        << p.x << ' ' << p.y << ' ' << p.z << ' ' << s.x << ' ' << s.y << ' '
        << s.z << ' ' << r.x << ' ' << r.y << ' ' << r.z << ' '
        << obj.getColor() << ' ' << obj.hasColorOverride() << ' '
        << obj.getIsLight() << '\n';
  }
  if (!out) {
    error = "Could not finish writing scene file: " + path.u8string();
    return false;
  }
  error.clear();
  return true;
}

bool loadScene(const fs::path &path, std::vector<SceneObject> &scene,
               SceneContext &ctx, std::string &error) {
  std::ifstream in(path);
  std::string header;
  int version;
  if (!(in >> header >> version) || header != "PUSHADOW" || version != 1) {
    error = "Invalid or unsupported scene file: " + path.u8string();
    return false;
  }
  float yaw, pitch, lightDistance, power, cameraYaw, cameraPitch, cameraDistance, fov;
  int bg;
  bool grid, outlines;
  size_t count;
  if (!(in >> yaw >> pitch >> lightDistance >> power >> cameraYaw >> cameraPitch
        >> cameraDistance >> fov >> bg >> grid >> outlines >> count) || count > 100000) {
    error = "Invalid scene data: " + path.u8string();
    return false;
  }
  std::vector<SceneObject> loaded;
  loaded.reserve(count);
  std::string warnings;
  for (size_t i = 0; i < count; ++i) {
    std::string type, name, source;
    Vector3D p, s, r;
    int color;
    bool overrideColor, light;
    if (!(in >> std::quoted(type) >> std::quoted(name) >> std::quoted(source)
          >> p.x >> p.y >> p.z >> s.x >> s.y >> s.z >> r.x >> r.y >> r.z
          >> color >> overrideColor >> light)) {
      error = "Invalid object data in scene file: " + path.u8string();
      return false;
    }
    SceneObject obj = [&]() {
      if (type == "box") return SceneObject::CreateBox(name, 1, 1, 1, color);
      if (type == "cube") return SceneObject::CreateCube(name, 1, color);
      if (type == "sphere") return SceneObject::CreateSphere(name, 1, color);
      if (type == "cylinder") return SceneObject::CreateCylinder(name, 0.5f, 1, color);
      if (type == "pyramid") return SceneObject::CreatePyramid(name, 1, 1, color);
      return SceneObject(name, std::make_shared<Mesh>(), {1, 1, 1}, color);
    }();
    if (type == "model") {
      fs::path modelPath = fs::u8path(source);
      if (modelPath.is_relative())
        modelPath = path.parent_path() / modelPath;
      std::error_code modelError;
      if (!fs::is_regular_file(modelPath, modelError)) {
        std::cerr << "Warning: missing model skipped: " << modelPath.u8string() << '\n';
        warnings += "Missing model skipped: " + modelPath.u8string() + "\n";
        continue;
      }
      std::string importError;
      obj = SceneObject::LoadModel(name, modelPath, importError);
      if (!importError.empty()) {
        std::cerr << "Warning: model skipped: " << modelPath.u8string() << ": " << importError << '\n';
        warnings += "Model skipped: " + modelPath.u8string() + ": " + importError + "\n";
        continue;
      }
    } else if (type != "box" && type != "cube" && type != "sphere" &&
               type != "cylinder" && type != "pyramid") {
      warnings += "Unknown object skipped: " + name + "\n";
      continue;
    }
    obj.setSize(s.x, s.y, s.z).setPosition(p).setRotation(r);
    if (overrideColor)
      obj.setColor(color);
    obj.setLight(light);
    loaded.push_back(std::move(obj));
  }
  scene = std::move(loaded);
  ctx.light.yaw = yaw;
  ctx.light.pitch = pitch;
  ctx.light.distance = lightDistance;
  ctx.light.power = power;
  ctx.camera.yaw = cameraYaw;
  ctx.camera.pitch = cameraPitch;
  ctx.camera.distance = cameraDistance;
  FOV_degrees = fov;
  background_color = bg;
  ctx.showGrid = grid;
  ctx.showOutlines = outlines;
  ctx.shadowMapDirty = true;
  ctx.sceneColorDirty = true;
  error = std::move(warnings);
  return true;
}

bool saveScreenshot(const std::vector<int> &buffer, std::string &detail) {
  const fs::path folder = picturesFolder();
  if (folder.empty()) {
    detail = "Could not find your Pictures folder.";
    return false;
  }
  std::error_code error;
  fs::create_directories(folder, error);
  if (error) {
    detail = folder.u8string() + ": " + error.message();
    return false;
  }
  const std::string stem = getTimestampFilename();
  fs::path path = folder / (stem + ".png");
  for (int copy = 1; fs::exists(path, error); ++copy)
    path = folder / (stem + '_' + std::to_string(copy) + ".png");
  detail = path.u8string();
  if (error) {
    detail += ": " + error.message();
    return false;
  }

  // stb хочет RGB по байтам, а не наши хексы
  std::vector<unsigned char> rgb(buffer.size() * 3);
  for (size_t i = 0; i < buffer.size(); ++i) {
    const int color = buffer[i];
    rgb[i * 3] = static_cast<unsigned char>(color >> 16);
    rgb[i * 3 + 1] = static_cast<unsigned char>(color >> 8);
    rgb[i * 3 + 2] = static_cast<unsigned char>(color);
  }
  std::ofstream out(path, std::ios::binary);
  if (!out) {
    detail += ": could not open for writing.";
    return false;
  }
  const int encoded = stbi_write_png_to_func(
      [](void *file, void *data, int size) {
        static_cast<std::ofstream *>(file)->write(static_cast<const char *>(data), size);
      }, &out, WIDTH, HEIGHT, 3, rgb.data(), WIDTH * 3);
  out.close();
  if (!encoded || !out) {
    fs::remove(path, error);
    detail += encoded ? ": could not finish writing." : ": PNG encoding failed.";
    return false;
  }
  return true;
}

int main() {
  setlocale(LC_ALL, "");

  std::vector<int> scene_buffer(WIDTH * HEIGHT);
  std::vector<int> pixel_buffer;
  std::vector<float> z_buffer(WIDTH * HEIGHT, 1.0f);

  SceneContext ctx;
  SceneEditor editor;
  std::vector<SceneObject> clipboard;
  int spawnCounter = 1;
  std::string modelImportError;

  struct mfb_window *window = mfb_open("PuShadow", WIDTH, HEIGHT);
  if (!window) {
    std::cerr << "Окно не было открыто. :(";
    return 1;
  }

  // инициализация imgui
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();

  // дизайн
  ImGuiStyle &style = ImGui::GetStyle();
  style.WindowRounding = 8.0f;
  style.FrameRounding = 5.0f;
  style.GrabRounding = 4.0f;
  style.ChildRounding = 5.0f;
  style.WindowPadding = ImVec2(12.0f, 12.0f);
  style.FramePadding = ImVec2(8.0f, 5.0f);
  style.ItemSpacing = ImVec2(8.0f, 8.0f);

  ImVec4 *colors = style.Colors;
  colors[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.12f, 0.14f, 0.94f);
  colors[ImGuiCol_FrameBg] = ImVec4(0.18f, 0.20f, 0.23f, 1.00f);
  colors[ImGuiCol_FrameBgHovered] = ImVec4(0.24f, 0.27f, 0.31f, 1.00f);
  colors[ImGuiCol_Button] = ImVec4(0.20f, 0.45f, 0.75f, 1.00f);
  colors[ImGuiCol_ButtonHovered] = ImVec4(0.26f, 0.55f, 0.88f, 1.00f);
  colors[ImGuiCol_Header] = ImVec4(0.20f, 0.45f, 0.75f, 0.80f);

  ImGuiIO &io = ImGui::GetIO();
  io.DisplaySize = ImVec2((float)WIDTH, (float)HEIGHT);
  io.FontGlobalScale = 1.0f;

  unsigned char *font_pixels = nullptr;
  int font_width = 0, font_height = 0;
  io.Fonts->GetTexDataAsRGBA32(&font_pixels, &font_width, &font_height);
  io.Fonts->SetTexID((ImTextureID)(intptr_t)1);

  // идем дальше
  mfb_set_user_data(window, &ctx);

  mfb_set_target_fps(0);
  mfb_set_keyboard_callback(window, SceneContext::readkeys);
  mfb_set_active_callback(window, SceneContext::onFocus);
  mfb_set_mouse_move_callback(window, SceneContext::onMouseMove);
  mfb_set_mouse_scroll_callback(window, SceneContext::onMouseScroll);
  mfb_set_mouse_button_callback(window, SceneContext::onMouseButton);
  mfb_set_char_input_callback(window, SceneContext::onCharInput);

  auto floor_grid = createGrid(12, 1.0f);
  std::vector<SceneObject> scene;

  scene.push_back(SceneObject::CreateSphere("Sun", 0.35f, bulb_color)
                      .setLight(true)); // preffered to not edit;  a single sun.
  // or do as you wish lmao

  //  =====================================
  // ||                                    ||
  // || here lie your objects              ||
  // || examples are in README.md          ||
  // || or just check SceneObject methods  ||
  // || thats a "you" problem from now     ||
  // || do as you desire :))               ||
  // ||                     --truly yours, ||
  // ||                             nsulti ||
  //  ======================================

  std::vector<Vector3D> screen_verts;
  std::vector<Vector3D> world_verts;
  std::vector<Vector3D> shadow_screen_verts;
  std::vector<Vector3D> light_verts;
  auto lastFrame = std::chrono::steady_clock::now();
  using RenderSettings = std::tuple<float, float, float, float, float, int, bool, bool>;
  RenderSettings lastSettings{};
  std::string screenshotStatus, screenshotDetail;
  std::string sceneStatus, sceneDetail;
  fs::path currentScenePath = fs::current_path() / "PuShadow.autosave.scene";
  bool autosaveEnabled = false;
  int autosaveMinutes = 5;
  auto lastAutosave = std::chrono::steady_clock::now();

  while (true) {
    // still imgui
    const auto now = std::chrono::steady_clock::now();
    io.DeltaTime = std::max(
        1.0e-6f, std::chrono::duration<float>(now - lastFrame).count());
    lastFrame = now;
    bool screenshot = false, remove = false, duplicate = false;

    ImGui::NewFrame();
    editor.update(scene, ctx, mfb_is_window_active(window));
    if (ctx.showUI) {
      ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_FirstUseEver);
      ImGui::Begin("Scene Controls", nullptr,
                   ImGuiWindowFlags_AlwaysAutoResize);

      ImGui::BeginDisabled(editor.interacting());
      ImGui::Text("FPS: %.1f", io.Framerate);
      ImGui::SameLine();
      ImGui::Text("Press H to hide this menu.");
      float halfBtnWidth =
          (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) *
          0.5f;
      if (ImGui::Button("Screenshot", ImVec2(halfBtnWidth, 0))) {
        screenshot = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("Save Scene", ImVec2(halfBtnWidth, 0))) {
        const char *patterns[] = {"*.scene"};
        const char *selectedPath = tinyfd_saveFileDialog("Save scene", currentScenePath.u8string().c_str(), 1,
                                                         patterns, "PuShadow scene");
        if (selectedPath) {
          currentScenePath = fs::u8path(selectedPath);
          const bool saved = saveScene(currentScenePath, scene, ctx, sceneDetail);
          sceneStatus = saved ? "Scene saved" : "Scene save failed";
          if (saved) lastAutosave = std::chrono::steady_clock::now();
        }
      }
      if (ImGui::Button("Open Scene", ImVec2(halfBtnWidth, 0))) {
        const char *patterns[] = {"*.scene"};
        const char *selectedPath = tinyfd_openFileDialog("Open scene", currentScenePath.u8string().c_str(),
                                                         1, patterns, "PuShadow scene", 0);
        if (selectedPath) {
          currentScenePath = fs::u8path(selectedPath);
          if (loadScene(currentScenePath, scene, ctx, sceneDetail)) {
            sceneStatus = "Scene loaded";
            editor.selected.clear();
          } else sceneStatus = "Scene load failed";
        }
      }
      ImGui::SameLine();
      if (ImGui::Button(autosaveEnabled ? "Autosave: On" : "Autosave: Off", ImVec2(halfBtnWidth, 0))) {
        autosaveEnabled = !autosaveEnabled;
        if (autosaveEnabled)
          lastAutosave = std::chrono::steady_clock::now();
      }
      ImGui::SliderInt("Autosave interval (minutes)", &autosaveMinutes, 1, 60);
      if (!sceneStatus.empty()) {
        ImGui::TextUnformatted(sceneStatus.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", sceneDetail.c_str());
      }
      ImGui::SliderFloat("Light Power", &ctx.light.power, 0.2f, 2.5f);
      if (ImGui::SliderInt("Material gloss", &specularExponent, 1, 256)) {
        ctx.sceneColorDirty = true;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Controls highlight sharpness. Higher values make it tighter.");
      if (ImGui::SliderAngle("Sun Pitch", &ctx.light.pitch, 20.0f, 90.0f)) {
        ctx.shadowMapDirty = true;
      }
      if (ImGui::SliderAngle("Sun Yaw", &ctx.light.yaw, -180.0f, 180.0f)) {
        ctx.shadowMapDirty = true;
      }
      ImGui::SliderFloat("Field of View", &FOV_degrees, 25.0f, 120.0f,
                         "%.0f deg");
      float bgRgb[3];
      Color::FromHex(background_color).ToFloat3(bgRgb);
      if (ImGui::ColorEdit3("Background", bgRgb)) {
        background_color = Color::FromFloat3(bgRgb).ToHex();
      }
      ImGui::Separator();
      ImGui::Checkbox("Show Grid", &ctx.showGrid);
      ImGui::SameLine();
      ImGui::Checkbox("Show Outlines", &ctx.showOutlines);

      if (ImGui::Button("+ Box", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Box #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateBox(name, 3.0f, 1.5f, 2.0f, 0x4ECDC4)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        editor.select((int)scene.size() - 1, false, scene);
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ Cube", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Cube #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateCube(name, 2.0f, 0x00AEFF)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        editor.select((int)scene.size() - 1, false, scene);
        ctx.shadowMapDirty = true;
      }

      if (ImGui::Button("+ Sphere", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Sphere #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateSphere(name, 1.5f, 0xFF6B6B)
                            .setPosition({0.0f, 1.5f, 0.0f}));
        editor.select((int)scene.size() - 1, false, scene);
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ Cylinder", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Cylinder #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateCylinder(name, 1.0f, 2.0f, 0xA55EEA)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        editor.select((int)scene.size() - 1, false, scene);
        ctx.shadowMapDirty = true;
      }

      if (ImGui::Button("+ Pyramid", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Pyramid #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreatePyramid(name, 2.0f, 2.0f, 0xF7B731)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        editor.select((int)scene.size() - 1, false, scene);
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ Model", ImVec2(halfBtnWidth, 0))) {
        const char *selectedPath = tinyfd_openFileDialog(
            "Select a 3D model", "", static_cast<int>(std::size(modelFilePatterns)),
            modelFilePatterns, "3D models (OBJ, glTF, GLB, FBX, DAE, PLY, STL)", 0);
        if (selectedPath != nullptr) {
          const auto path = std::filesystem::u8path(selectedPath);
          const std::string name = path.stem().u8string() + " #" + std::to_string(spawnCounter);
          SceneObject loaded = SceneObject::LoadModel(name, path, modelImportError);
          if (modelImportError.empty()) {
            ++spawnCounter;
            scene.push_back(std::move(loaded));
            editor.select((int)scene.size() - 1, false, scene);
            ctx.shadowMapDirty = true;
          }
        }
      }

      if (!modelImportError.empty()) {
        ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.4f, 1.0f), "Model import failed");
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", modelImportError.c_str());
      }
      ImGui::TextDisabled("Ctrl-click to toggle selection");
      ImGui::BeginChild("Object List", ImVec2(0, 140), true);
      for (int i = 0; i < (int)scene.size(); i++) {
        ImGui::PushID(i);
        if (ImGui::Selectable(scene[i].getName().c_str(), editor.contains(i)))
          editor.select(i, io.KeyCtrl, scene);
        ImGui::PopID();
      }
      ImGui::EndChild();

      if (editor.editable(scene)) {
        const int active = editor.active();
        SceneObject &obj = scene[active];
        if (editor.selected.size() > 1)
          ImGui::Text("%zu selected | Active: %s", editor.selected.size(),
                      obj.getName().c_str());

        if (ImGui::RadioButton("Move handles", !editor.rotate))
          editor.rotate = false;
        ImGui::SameLine();
        if (ImGui::RadioButton("Rotate rings", editor.rotate))
          editor.rotate = true;
        ImGui::TextDisabled("Shift: fine handle drag | Ctrl-click fields to type");

        const Vector3D pos = obj.getPosition();
        float xyz[] = {pos.x, pos.y, pos.z};
        if (ImGui::DragFloat3("Position XYZ", xyz, 0.01f, 0.0f, 0.0f, "%.3f")) {
          editor.translate(scene, Vector3D{xyz[0], xyz[1], xyz[2]} - pos);
          ctx.shadowMapDirty = true;
        }

        const Vector3D rot = obj.getRotation();
        constexpr float degrees = 180.0f / pi;
        float angles[] = {rot.x * degrees, rot.y * degrees, rot.z * degrees};
        if (ImGui::DragFloat3("Rotation XYZ", angles, 0.1f, 0.0f, 0.0f, "%.2f deg")) {
          const Matrix_4x4 oldOrientation = obj.getOrientation();
          obj.setRotation({angles[0] / degrees, angles[1] / degrees,
                           angles[2] / degrees});
          editor.applyRotation(scene, obj.getOrientation() * oldOrientation.rotationTranspose(),
                               active);
          ctx.shadowMapDirty = true;
        }

        ImGui::Separator();
        if (editor.selected.size() > 1)
          ImGui::TextDisabled("Scale and color edit the active object only.");
        ImGui::Checkbox("Uniform scale", &editor.uniformScale);
        const Vector3D scale = obj.getScale();
        constexpr ImGuiSliderFlags clampScale = ImGuiSliderFlags_AlwaysClamp;
        if (editor.uniformScale) {
          float value = scale.x;
          const float minX = 0.01f * scale.x / std::min({scale.x, scale.y, scale.z});
          const float maxX = 100.0f * scale.x / std::max({scale.x, scale.y, scale.z});
          if (ImGui::DragFloat("Scale (proportional)", &value, 0.01f, minX, maxX,
                               "%.3f", clampScale)) {
            const float ratio = value / scale.x;
            obj.setSize(value, scale.y * ratio, scale.z * ratio);
            ctx.shadowMapDirty = true;
          }
        } else {
          float axes[] = {scale.x, scale.y, scale.z};
          if (ImGui::DragFloat3("Scale XYZ", axes, 0.01f, 0.01f, 100.0f, "%.3f", clampScale)) {
            obj.setSize(axes[0], axes[1], axes[2]);
            ctx.shadowMapDirty = true;
          }
        }

        float rgb[3];
        Color::FromHex(obj.getColor()).ToFloat3(rgb);
        if (ImGui::ColorEdit3("Color", rgb)) {
          obj.setColor(Color::FromFloat3(rgb).ToHex());
          ctx.sceneColorDirty = true;
        }

        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.18f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.24f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
        remove = ImGui::Button("Delete", ImVec2(halfBtnWidth, 0));
        ImGui::PopStyleColor(3);
        ImGui::SameLine();
        duplicate = ImGui::Button("Duplicate", ImVec2(halfBtnWidth, 0));
      } else if (editor.active() >= 0) {
        ImGui::TextDisabled("Use the light controls above to edit the Sun.");
      }

      ImGui::EndDisabled();
      ImGui::End();
    }

    bool paste = false;
    if (mfb_is_window_active(window) && !editor.interacting() &&
        !ImGui::IsAnyItemActive()) {
      if (editor.editable(scene) && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C)) {
        clipboard.clear();
        for (int index : editor.selected)
          clipboard.push_back(scene[index]);
      }
      paste = !clipboard.empty() && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V);
      remove |= editor.editable(scene) &&
                (ImGui::IsKeyChordPressed(ImGuiKey_Delete) ||
                 ImGui::IsKeyChordPressed(ImGuiKey_Backspace));
    }
    if (remove) {
      std::sort(editor.selected.begin(), editor.selected.end());
      auto removeIndex = editor.selected.begin();
      int write = 0;
      for (int read = 0; read < (int)scene.size(); ++read) {
        if (removeIndex != editor.selected.end() && read == *removeIndex) {
          ++removeIndex;
        } else {
          if (write != read)
            scene[write] = std::move(scene[read]);
          ++write;
        }
      }
      scene.erase(scene.begin() + write, scene.end());
      editor.select(-1, false, scene);
      ctx.shadowMapDirty = true;
    } else if (duplicate || paste) {
      const size_t count = paste ? clipboard.size() : editor.selected.size();
      scene.reserve(scene.size() + count);
      editor.selected.resize(count);
      for (size_t i = 0; i < count; ++i) {
        SceneObject copy = paste ? clipboard[i] : scene[editor.selected[i]];
        copy.setName(copy.getName() + "_copy #" + std::to_string(spawnCounter++));
        copy.setPosition(copy.getPosition() + Vector3D{1, 0, 0});
        editor.selected[i] = (int)scene.size();
        scene.push_back(std::move(copy));
      }
      ctx.shadowMapDirty = true;
    }

    // are you done designing yet? (totally not a children of bodom reference)

    const EditorView view(ctx.camera);
    const RenderSettings settings{ctx.camera.yaw, ctx.camera.pitch,
                                  ctx.camera.distance, FOV_degrees,
                                  ctx.light.power, background_color,
                                  ctx.showGrid, ctx.showOutlines};
    // не гоняем сцену заново, если мышка просто гуляет по менюшке
    if (ctx.shadowMapDirty || ctx.sceneColorDirty || settings != lastSettings) {
      lastSettings = settings;
      ctx.sceneColorDirty = false;
      std::fill(scene_buffer.begin(), scene_buffer.end(), background_color);
      std::fill(z_buffer.begin(), z_buffer.end(), 1.0f);

      const Matrix_4x4 &viewProjection = view.viewProjection;
      const Vector3D camPos = view.eye;
      Vector3D lightPos = ctx.light.getPos();

      for (auto &obj : scene) {
        if (obj.getIsLight()) {
          obj.setPosition(lightPos);
          obj.setColor(getSunColor(ctx.light.power));
        }
      }

      Matrix_4x4 lightVP = getLightViewProj(lightPos, LIGHT_HALF_EXTENT);

      if (ctx.shadowMapDirty) {
        std::fill(shadow_map.begin(), shadow_map.end(), 1.0e9f);

        for (const auto &obj : scene) {
          if (obj.getIsLight())
            continue;

          const Mesh &mesh = obj.getMesh();
          Matrix_4x4 model = obj.getModelMatrix();

          const Matrix_4x4 lightMVP = lightVP * model;
          const size_t vertCount = mesh.vertices.size();
          light_verts.resize(vertCount);
          for (size_t i = 0; i < vertCount; i++)
            light_verts[i] = lightMVP * mesh.vertices[i];

          for (const Triangle &tri : mesh.faces)
            rasterize_shadow_triangle(&light_verts[tri.v1], &light_verts[tri.v2],
                                      &light_verts[tri.v3]);
        }
        ctx.shadowMapDirty = false;
      }
      if (ctx.showGrid) {
        for (const auto &line : floor_grid) { // пол
          draw_line_3d(line.start, line.end, viewProjection, scene_buffer,
                       z_buffer, dot_wireframe_color, true);
        }
      }
      for (const auto &obj : scene) { // обрабатываем каждый объект
        const Mesh &mesh = obj.getMesh();
        Matrix_4x4 model = obj.getModelMatrix();
        int objColor = obj.getColor();
        const bool isLight = obj.getIsLight();
        const Matrix_3x3 normalMatrix = model.normal_matrix();

        const int vertCount = static_cast<int>(mesh.vertices.size());
        world_verts.resize(vertCount);
        screen_verts.resize(vertCount);
        if (!isLight)
          shadow_screen_verts.resize(vertCount);

        render_range(0, vertCount, vertCount / 1024, [&](int i) {
          world_verts[i] = model * mesh.vertices[i];
          screen_verts[i] = viewProjection * world_verts[i];

          if (isLight)
            return;

          Vector3D lp = lightVP * world_verts[i];
          screen_verts[i].lsx = (lp.x + 1.0f) * 0.5f * SHADOW_MAP_SIZE;
          screen_verts[i].lsy = (1.0f - lp.y) * 0.5f * SHADOW_MAP_SIZE;
          screen_verts[i].lsz = lp.z;

          Vector3D shadowWorld = projectShadowPoint(world_verts[i], lightPos);
          shadow_screen_verts[i] = viewProjection * shadowWorld;

          Vector3D normal = (normalMatrix * mesh.vertexNormals[i]).normalize();
          Vector3D toLight = (lightPos - world_verts[i]).normalize();
          // вектора: нормали, к свету, к камере
          float diffuse = std::max(0.0f, normal.cosine(toLight));
          // та же логика света, что и в прошлой версии
          float finalLight = ambient + ctx.light.power * diffuse;
          if (finalLight < 1.0f) {
            Vector3D toCamera = (camPos - world_verts[i]).normalize();
            Vector3D H = (toLight + toCamera).normalize();
            float specular = std::max(0.0f, normal.cosine(H));
            specular = std::pow(specular, specularExponent);
            finalLight += ctx.light.power * specular;
          }
          screen_verts[i].light = std::clamp(finalLight, 0.0f, 1.0f);
        });

        if (!isLight) {
          for (const auto &tri : mesh.faces) {
            if (shadow_screen_verts[tri.v1].inv_w <= 0.0f ||
                shadow_screen_verts[tri.v1].inv_w > 1.5f ||
                shadow_screen_verts[tri.v2].inv_w <= 0.0f ||
                shadow_screen_verts[tri.v2].inv_w > 1.5f ||
                shadow_screen_verts[tri.v3].inv_w <= 0.0f ||
                shadow_screen_verts[tri.v3].inv_w > 1.5f)
              continue;
            fill_triangle<false>(&shadow_screen_verts[tri.v1],
                                 &shadow_screen_verts[tri.v2],
                                 &shadow_screen_verts[tri.v3], scene_buffer,
                                 z_buffer, floor_shadow_color);
          }
        }

        for (size_t i = 0; i < mesh.faces.size(); i++) {
          const Triangle &tri = mesh.faces[i];
          const Vector3D &faceNormal = mesh.faceNormals[i];
          if (screen_verts[tri.v1].inv_w <= 0.0f ||
              screen_verts[tri.v1].inv_w > 1.5f ||
              screen_verts[tri.v2].inv_w <= 0.0f ||
              screen_verts[tri.v2].inv_w > 1.5f ||
              screen_verts[tri.v3].inv_w <= 0.0f ||
              screen_verts[tri.v3].inv_w > 1.5f) {
            continue;
          }
          Vector3D worldFaceNormal = normalMatrix * faceNormal;
          const auto *material = obj.getFaceMaterial(tri);
          if ((!material || !material->twoSided) &&
              worldFaceNormal.cosine(camPos - world_verts[tri.v1]) <= 0.0f)
            continue;
          const Vector3D &la = screen_verts[tri.v1];
          const Vector3D &lb = screen_verts[tri.v2];
          const Vector3D &lc = screen_verts[tri.v3];
          if (isLight) {
            fill_triangle<false>(&la, &lb, &lc, scene_buffer, z_buffer, objColor);
            continue;
          }

          Vector3D toLight = (lightPos - world_verts[tri.v1]).normalize();
          float faceNdotL =
              std::clamp(worldFaceNormal.normalize().cosine(toLight), 0.0f, 1.0f);
          const float lightArea = (lb.lsx - la.lsx) * (lc.lsy - la.lsy) -
                                  (lb.lsy - la.lsy) * (lc.lsx - la.lsx);

          float lightSlope = 0.0f;
          if (std::abs(lightArea) > 1e-6f) {
            const float dzdx = ((lb.lsz - la.lsz) * (lc.lsy - la.lsy) -
                                (lc.lsz - la.lsz) * (lb.lsy - la.lsy)) /
                               lightArea;
            const float dzdy = ((lb.lsx - la.lsx) * (lc.lsz - la.lsz) -
                                (lc.lsx - la.lsx) * (lb.lsz - la.lsz)) /
                               lightArea;
            lightSlope = std::abs(dzdx) + std::abs(dzdy);
          }

          float faceShadowBias = std::clamp(0.0005f + 1.5f * lightSlope +
                                                0.001f * (1.0f - faceNdotL),
                                            0.0005f, 0.02f);

          std::array<TexCoord, 3> uv;
          const SurfaceMaterial *texture = nullptr;
          if (obj.usesMaterialColor() && material && material->texture && tri.uv[0] >= 0) {
            texture = material;
            for (int corner = 0; corner < 3; ++corner)
              uv[corner] = mesh.texCoords[tri.uv[corner]];
          }
          fill_triangle<true>(&la, &lb, &lc, scene_buffer, z_buffer,
                              obj.getFaceColor(material), faceShadowBias, texture, uv);
        }
        if (ctx.showOutlines) {
          for (const auto &edge : mesh.edges) {
            draw_line_3d(world_verts[edge.v1], world_verts[edge.v2],
                         viewProjection, scene_buffer, z_buffer,
                         dot_wireframe_color, true);
          }
        }
      }

    }

    // back to imgui
    if (screenshot) {
      const bool saved = saveScreenshot(scene_buffer, screenshotDetail);
      screenshotStatus = saved ? "Saved to Pictures (hover for path)"
                               : "Screenshot failed (hover for details)";
    }
    int *frame = scene_buffer.data();
    if (ctx.showUI) {
      editor.draw(scene, view);
      ImGui::Render();
      pixel_buffer = scene_buffer;
      renderImGuiToBuffer(ImGui::GetDrawData(), pixel_buffer, font_pixels,
                          font_width, font_height, io.Fonts->TexUvWhitePixel);
      frame = pixel_buffer.data();
    } else {
      ImGui::EndFrame();
    }
    int state = mfb_update_ex(window, frame, WIDTH, HEIGHT);
    if (state < 0 || !mfb_wait_sync(window))
      break;
    if (autosaveEnabled && std::chrono::steady_clock::now() - lastAutosave >=
                               std::chrono::minutes(autosaveMinutes)) {
      if (saveScene(currentScenePath, scene, ctx, sceneDetail)) {
        sceneStatus = "Autosaved";
        lastAutosave = std::chrono::steady_clock::now();
      } else {
        sceneStatus = "Autosave failed";
        std::cerr << "Warning: autosave failed: " << sceneDetail << '\n';
        lastAutosave = std::chrono::steady_clock::now();
      }
    }
  }
  ImGui::DestroyContext();
  return 0;
}
