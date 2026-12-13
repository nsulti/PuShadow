#define STBIW_WINDOWS_UTF8
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "imgui.h"
#include "stb_image_write.h"
#include "tinyfiledialogs.h"
#include <MiniFB.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <sstream>
#include <vector>

#ifdef _OPENMP
#include <omp.h>
#endif

// важные константы
const int WIDTH = 1280;
const int HEIGHT = 960;
const float pi = 3.1415926535f;
float FOV_degrees = 90.0f;

const float ambient = 0.3f;
constexpr int shiny = 128;

// изменяемые глобальные переменные
// float multiplier = 0.5f; бывшие костыли, оставляю на память в честь моего
// float step = 0.5f;       позора
float light_power = 1.0f;
int dot_wireframe_color = 0x000000;
int dot_horizon_color = 0xCFCFCF;
int shadow_color = 0xFFFFFF;
int background_color = 0xFFFFFF;
int bulb_color = 0xFFE297;
int floor_shadow_color = 0x505050;
// градусы для матриц вращения

struct Triangle {
  int v1, v2, v3;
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
  std::vector<Triangle> faces;
  std::vector<Vector3D> faceNormals;
  std::vector<Vector3D> vertexNormals;
  std::vector<Edge> edges;

  void computeNormals() {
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
  bool isLight = false;
  bool isBox = false;         // a hack? sure
  Vector3D rotation{0, 0, 0}; // X, Y, Z. pitch/yaw/roll

public:
  SceneObject(std::string objectName, std::shared_ptr<Mesh> objectMesh,
              Vector3D objectSize = {1, 1, 1}, int objectColor = 0x00AEFF)
      : name(std::move(objectName)), scale(objectSize),
        mesh(std::move(objectMesh)), color(objectColor) {}

  Matrix_4x4 getModelMatrix() const {
    Matrix_4x4 T = {1, 0, 0, position.x, 0, 1, 0, position.y,
                    0, 0, 1, position.z, 0, 0, 0, 1};
    Matrix_4x4 R = Matrix_4x4::RotationY(rotation.y) *
                   Matrix_4x4::RotationX(rotation.x) *
                   Matrix_4x4::RotationZ(rotation.z);
    Matrix_4x4 S = {scale.x, 0, 0,       0, 0, scale.y, 0, 0,
                    0,       0, scale.z, 0, 0, 0,       0, 1};

    return T * R * S;
  }

  SceneObject &setPosition(Vector3D pos) {
    position = pos;
    return *this;
  }
  SceneObject &setSize(float w, float h, float d) {
    scale = {w, h, d};
    return *this;
  }
  SceneObject &setSize(float s) {
    scale = {s, s, s};
    return *this;
  }

  SceneObject &setLight(bool val) {
    isLight = val;
    return *this;
  }
  bool getIsLight() const { return isLight; }
  SceneObject &setColor(int newColor) {
    color = newColor;
    return *this;
  }

  SceneObject &setName(std::string newName) {
    name = newName;
    return *this;
  }

  const std::string &getName() const { return name; }
  Vector3D &getPositionRef() { return position; }
  const Mesh &getMesh() const { return *mesh; }
  int getColor() const { return color; }
  Vector3D getPosition() const { return position; }
  Vector3D &getScaleRef() { return scale; }
  bool getIsBox() { return isBox; }
  Vector3D &getRotationRef() { return rotation; }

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

    SceneObject obj(name, unitBox, {w, h, d}, color);
    obj.isBox = true;
    return obj;
  }
  static SceneObject CreateCube(const std::string &name, float size,
                                int color = 0x00AEFF) {
    SceneObject obj = CreateBox(name, size, size, size, color);
    obj.isBox = false;
    return obj;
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
    return SceneObject(name, unitSphere, {radius, radius, radius}, color);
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

    SceneObject obj(name, unitPyramid, {baseSize, height, baseSize}, color);
    obj.isBox = true;
    return obj;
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

    SceneObject obj(name, unitCylinder, {radius * 2.0f, height, radius * 2.0f},
                    color);
    obj.isBox = true;
    return obj;
  }

  static SceneObject ParseOBJ(const std::string &name,
                              const std::string &filepath, float scale = 1.0f,
                              int color = 0xFFFFFF) {

    auto mesh = std::make_shared<Mesh>();
    std::ifstream file(std::filesystem::u8path(filepath));
    if (!file.is_open()) {
      std::cerr << "Failed to open OBJ: " << filepath << ".\n";
      return SceneObject(name, mesh, {scale, scale, scale}, color);
    }

    std::string line;
    while (std::getline(file, line)) {
      if (line.empty() || line[0] == '#')
        continue;

      std::istringstream iss(line);
      std::string prefix;
      iss >> prefix;
      if (prefix == "v") {
        float x, y, z;
        if (iss >> x >> y >> z) {
          mesh->vertices.push_back(Vector3D{x, y, z});
        }
      } else if (prefix == "f") {
        std::vector<int> faceIndices;
        std::string token;

        while (iss >> token) {
          size_t SlashPos = token.find('/');
          std::string vStr = (SlashPos == std::string::npos)
                                 ? token
                                 : token.substr(0, SlashPos);

          if (vStr.empty())
            continue;

          int idx = std::stoi(vStr);

          if (idx < 0) {
            idx = static_cast<int>(mesh->vertices.size()) + idx;
          } else {
            idx -= 1;
          }
          faceIndices.push_back(idx);
        }

        for (size_t i = 1; i + 1 < faceIndices.size(); i++) {
          mesh->faces.push_back(
              Triangle{faceIndices[0], faceIndices[i], faceIndices[i + 1]});
        }
      }
    }

    // центрируем модель по 0,0,0

    if (!mesh->vertices.empty()) {
      float minX = mesh->vertices[0].x, maxX = minX;
      float minY = mesh->vertices[0].y, maxY = minY;
      float minZ = mesh->vertices[0].z, maxZ = minZ;

      for (const auto &v : mesh->vertices) {
        minX = std::min(minX, v.x);
        maxX = std::max(maxX, v.x);
        minY = std::min(minY, v.y);
        maxY = std::max(maxY, v.y);
        minZ = std::min(minZ, v.z);
        maxZ = std::max(maxZ, v.z);
      }

      float maxExtent = std::max({maxX - minX, maxY - minY, maxZ - minZ});
      float normScale = (maxExtent > 1e-6f) ? (1.0f / maxExtent) : 1.0f;

      float centerX = (minX + maxX) * 0.5f;
      float centerZ = (minZ + maxZ) * 0.5f;
      for (auto &v : mesh->vertices) {
        v.x = (v.x - centerX) * normScale;
        v.y = (v.y - minY) * normScale;
        v.z = (v.z - centerZ) * normScale;
      }
    }

    mesh->computeNormals();
    mesh->computeEdges();
    return SceneObject(name, mesh, {scale, scale, scale}, color);
  }

  bool hasVertexBelowFloor(float floorY = 0.0f) const {
    Matrix_4x4 model = getModelMatrix();
    for (const auto &v : mesh->vertices) {
      float worldY =
          model.m[4] * v.x + model.m[5] * v.y + model.m[6] * v.z + model.m[7];
      if (worldY < floorY - 1e-4f) {
        return true;
      }
    }
    return false;
  }
};

class Camera {
private:
  Vector3D target{0, 1, 0};
  float FOV = FOV_degrees * pi / 180.0f;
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

  Matrix_4x4 getViewMatrix() const {
    Vector3D pos = getPos();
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

  Matrix_4x4 getViewProjMatrix() const {
    return getProjMatrix() * getViewMatrix();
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

  int mouseX = 0;
  int mouseY = 0;
  bool mouseDown = false;
  int activeSliderId = 0;

  bool showUI = true;
  bool showGrid = true;
  bool showOutlines = true;

  static void onMouseMove(struct mfb_window *window, int x, int y) {
    ImGui::GetIO().AddMousePosEvent((float)x, (float)y);

    SceneContext *ctx = static_cast<SceneContext *>(mfb_get_user_data(window));
    if (!ctx)
      return;
    int dx = x - ctx->mouseX;
    int dy = y - ctx->mouseY;

    ctx->mouseX = x;
    ctx->mouseY = y;

    if (ctx->mouseDown && !ImGui::GetIO().WantCaptureMouse) {
      const float sensitivity = 0.005f;
      ctx->camera.yaw -= dx * sensitivity;
      ctx->camera.pitch =
          std::clamp(ctx->camera.pitch + dy * sensitivity, 0.05f, 1.5f);
    }
  }

  static void onMouseButton(struct mfb_window *window, mfb_mouse_button button,
                            mfb_key_mod mod, bool isPressed) {
    int btn = (button == MOUSE_BTN_1) ? 0 : (button == MOUSE_BTN_2) ? 1 : 2;
    ImGui::GetIO().AddMouseButtonEvent(btn, isPressed);

    SceneContext *ctx = static_cast<SceneContext *>(mfb_get_user_data(window));
    if (!ctx)
      return;
    if (button == MOUSE_BTN_1) {
      if (isPressed && !ImGui::GetIO().WantCaptureMouse) {
        ctx->mouseDown = true;
      } else if (!isPressed) {
        ctx->mouseDown = false;
      }
    }
  }

  static void onMouseScroll(struct mfb_window *window, mfb_key_mod mod,
                            float deltaX, float deltaY) {
    ImGui::GetIO().AddMouseWheelEvent(deltaX, deltaY);

    SceneContext *ctx = static_cast<SceneContext *>(mfb_get_user_data(window));

    if (!ctx || ImGui::GetIO().WantCaptureMouse)
      return;

    const float zoomSpeed = 0.75f;
    ctx->camera.distance =
        std::clamp(ctx->camera.distance - deltaY * zoomSpeed, 2.0f, 50.0f);
  }

  static void readkeys(struct mfb_window *window, mfb_key key, mfb_key_mod mod,
                       bool isPressed) {
    SceneContext *ctx = static_cast<SceneContext *>(mfb_get_user_data(window));
    if (ImGui::GetIO().WantCaptureKeyboard) {
      if (isPressed && key == KB_KEY_BACKSPACE)
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace, true);
      else if (!isPressed && key == KB_KEY_BACKSPACE)
        ImGui::GetIO().AddKeyEvent(ImGuiKey_Backspace, false);
      return;
    }

    if (!ctx || !isPressed)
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
  const float near = 0.01f;
  Vector4 p1 = viewProj.multVec4(world1);
  Vector4 p2 = viewProj.multVec4(world2);

  if (p1.w < near && p2.w < near)
    return;

  if (p1.w < near) {
    float t = (near - p1.w) / (p2.w - p1.w);
    p1.x += t * (p2.x - p1.x);
    p1.y += t * (p2.y - p1.y);
    p1.z += t * (p2.z - p1.z);
    p1.w = near;
  } else if (p2.w < near) {
    float t = (near - p2.w) / (p1.w - p2.w);
    p2.x += t * (p1.x - p2.x);
    p2.y += t * (p1.y - p2.y);
    p2.z += t * (p1.z - p2.z);
    p2.w = near;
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
                   int color, float shadowBias = 0.0f) {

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
        buffer[idx] = baseColor.Saturate(l).ToHex();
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

// okay then, lets dance!
void renderImGuiToBuffer(ImDrawData *draw_data, std::vector<int> &buffer,
                         const unsigned char *font_pixels, int font_w,
                         int font_h) {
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
  std::ostringstream oss;
  oss << "render_" << std::put_time(&tm_buf, "%Y%m%d_%H%M%S") << ".png";
  return oss.str();
}

// well that was easy
bool saveScreenshot(const std::string &filename, const std::vector<int> &buffer,
                    int width, int height) {
  std::vector<uint8_t> rgb(width * height *
                           3); // basically it exepcts [R, G, B] per one pixel
  for (int i = 0; i < width * height; i++) {
    Color c = Color::FromHex(buffer[i]);
    rgb[i * 3] = static_cast<uint8_t>(c.r);
    rgb[i * 3 + 1] = static_cast<uint8_t>(c.g);
    rgb[i * 3 + 2] = static_cast<uint8_t>(c.b);
  }
  return stbi_write_png(filename.c_str(), width, height, 3, rgb.data(),
                        width * 3) != 0;
}

int main() {
  setlocale(LC_ALL, "");

  std::vector<int> pixel_buffer(WIDTH * HEIGHT);
  std::vector<float> z_buffer(WIDTH * HEIGHT, 1.0f);

  SceneContext ctx;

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

  while (true) {
    // still imgui
    const auto now = std::chrono::steady_clock::now();
    io.DeltaTime = std::max(
        1.0e-6f, std::chrono::duration<float>(now - lastFrame).count());
    lastFrame = now;
    bool Screenshot = false;

    if (ctx.showUI) {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_FirstUseEver);
      ImGui::Begin("Scene Controls", nullptr,
                   ImGuiWindowFlags_AlwaysAutoResize);

      ImGui::Text("FPS: %.1f", io.Framerate);
      ImGui::SameLine();
      ImGui::Text("Press H to hide this menu.");
      if (ImGui::Button("Screenshot", ImVec2(-1.0f, 0))) {
        Screenshot = true;
      }
      ImGui::SliderFloat("Light Power", &ctx.light.power, 0.2f, 2.5f);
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
      static int spawnCounter = 1;
      static int selectedObj = 1;

      float halfBtnWidth =
          (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) *
          0.5f;

      if (ImGui::Button("+ Box", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Box #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateBox(name, 3.0f, 1.5f, 2.0f, 0x4ECDC4)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        selectedObj = (int)scene.size() - 1;
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ Cube", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Cube #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateCube(name, 2.0f, 0x00AEFF)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        selectedObj = (int)scene.size() - 1;
        ctx.shadowMapDirty = true;
      }

      if (ImGui::Button("+ Sphere", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Sphere #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateSphere(name, 1.5f, 0xFF6B6B)
                            .setPosition({0.0f, 1.5f, 0.0f}));
        selectedObj = (int)scene.size() - 1;
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ Cylinder", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Cylinder #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreateCylinder(name, 1.0f, 2.0f, 0xA55EEA)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        selectedObj = (int)scene.size() - 1;
        ctx.shadowMapDirty = true;
      }

      if (ImGui::Button("+ Pyramid", ImVec2(halfBtnWidth, 0))) {
        std::string name = "Pyramid #" + std::to_string(spawnCounter++);
        scene.push_back(SceneObject::CreatePyramid(name, 2.0f, 2.0f, 0xF7B731)
                            .setPosition({0.0f, 0.0f, 0.0f}));
        selectedObj = (int)scene.size() - 1;
        ctx.shadowMapDirty = true;
      }
      ImGui::SameLine();
      if (ImGui::Button("+ OBJ", ImVec2(halfBtnWidth, 0))) {
        const char *filterPatterns[1] = {"*.obj"};
        const char *selectedPath =
            tinyfd_openFileDialog("Select an OBJ model", "", 1, filterPatterns,
                                  "Wavefront OBJ (*.obj)", 0);
        if (selectedPath != nullptr) {
          std::string filename =
              std::filesystem::u8path(selectedPath).stem().u8string();
          std::string name = filename + " #" + std::to_string(spawnCounter++);

          SceneObject loaded =
              SceneObject::ParseOBJ(name, selectedPath, 1.0f, shadow_color);
          if (!loaded.getMesh().vertices.empty()) {
            scene.push_back(std::move(loaded));
            selectedObj = (int)scene.size() - 1;
            ctx.shadowMapDirty = true;
          }
        }
      }

      ImGui::BeginChild("Object List", ImVec2(0, 140), true);
      for (int i = 0; i < (int)scene.size(); i++) {
        ImGui::PushID(i);
        if (ImGui::Selectable(scene[i].getName().c_str(), selectedObj == i)) {
          selectedObj = i;
        }
        ImGui::PopID();
      }
      ImGui::EndChild();

      if (selectedObj >= 0 && selectedObj < (int)scene.size()) {
        SceneObject &obj = scene[selectedObj];
        if (!obj.getIsLight()) {
          Vector3D &pos = obj.getPositionRef();
          Vector3D &scl = obj.getScaleRef();
          Vector3D &rot = obj.getRotationRef();

          bool moved = false;
          bool changed = false;

          moved |= ImGui::SliderFloat("X", &pos.x, -10.0f, 10.0f);
          moved |= ImGui::SliderFloat("Y", &pos.y, 0.0f, 10.0f);
          moved |= ImGui::SliderFloat("Z", &pos.z, -10.0f, 10.0f);

          Vector3D prevRot = rot;

          bool rotChanged = false;

          rotChanged |= ImGui::SliderAngle("Rot X", &rot.x, -180.0f, 180.0f);
          rotChanged |= ImGui::SliderAngle("Rot Y", &rot.y, -180.0f, 180.0f);
          rotChanged |= ImGui::SliderAngle("Rot Z", &rot.z, -180.0f, 180.0f);

          if (rotChanged) {
            if (obj.hasVertexBelowFloor(0.0f)) {
              rot = prevRot;
            } else {
              changed = true;
            }
          }

          if (obj.getIsBox()) {
            changed |= ImGui::SliderFloat("Width (X)", &scl.x, 0.2f, 10.0f);
            changed |= ImGui::SliderFloat("Height (Y)", &scl.y, 0.2f, 10.0f);
            changed |= ImGui::SliderFloat("Depth (Z)", &scl.z, 0.2f, 10.0f);
          } else if (ImGui::SliderFloat("Scale", &scl.x, 0.2f, 10.0f)) {
            scl.y = scl.x;
            scl.z = scl.x;
            changed = true;
          }

          float rgb[3];
          Color::FromHex(obj.getColor()).ToFloat3(rgb);
          if (ImGui::ColorEdit3("Color", rgb)) {
            obj.setColor(Color::FromFloat3(rgb).ToHex());
          }

          if (moved || changed) {
            ctx.shadowMapDirty = true;
          }

          ImGui::Spacing();
          ImGui::PushStyleColor(ImGuiCol_Button,
                                ImVec4(0.75f, 0.18f, 0.18f, 1.0f));
          ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                ImVec4(0.88f, 0.24f, 0.24f, 1.0f));
          ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                                ImVec4(0.60f, 0.12f, 0.12f, 1.0f));
          float halfBtnWidth = (ImGui::GetContentRegionAvail().x -
                                ImGui::GetStyle().ItemSpacing.x) *
                               0.5f;

          if (ImGui::Button("Delete", ImVec2(halfBtnWidth, 0.0f))) {
            scene.erase(scene.begin() + selectedObj);
            if (selectedObj >= (int)scene.size()) {
              selectedObj = (int)scene.size() - 1;
            }
            ctx.shadowMapDirty = true;
          }
          ImGui::PopStyleColor(3);
          ImGui::PushStyleColor(ImGuiCol_Button,
                                ImVec4(0.18f, 0.48f, 0.75f, 1.0f));
          ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                ImVec4(0.24f, 0.58f, 0.88f, 1.0f));
          ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                                ImVec4(0.12f, 0.38f, 0.60f, 1.0f));
          ImGui::SameLine();
          if (ImGui::Button("Duplicate", ImVec2(halfBtnWidth, 0.0f))) {
            SceneObject copy = scene[selectedObj];

            std::string new_name =
                copy.getName() + "_copy #" + std::to_string(scene.size());

            copy.setName(new_name);
            Vector3D curr_pos = copy.getPosition();
            copy.setPosition({curr_pos.x + 1.0f, curr_pos.y, curr_pos.z});
            scene.push_back(copy);
            ctx.shadowMapDirty = true;
          }
          ImGui::PopStyleColor(3);
        } else {
          ImGui::TextDisabled("(Sun cannot be deleted or duplicated.)");
        }
      }

      ImGui::End();
    }

    // are you done designing yet? (totally not a children of bodom reference)

    std::fill(pixel_buffer.begin(), pixel_buffer.end(), background_color);
    std::fill(z_buffer.begin(), z_buffer.end(), 1.0f);

    Matrix_4x4 viewProjection = ctx.camera.getViewProjMatrix();
    Vector3D camPos = ctx.camera.getPos(); // необходимая подготовка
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
        draw_line_3d(line.start, line.end, viewProjection, pixel_buffer,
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
          for (int power = 1; power < shiny; power *= 2)
            specular *= specular;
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
                               &shadow_screen_verts[tri.v3], pixel_buffer,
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
        if (worldFaceNormal.cosine(camPos - world_verts[tri.v1]) <= 0.0f)
          continue;
        const Vector3D &la = screen_verts[tri.v1];
        const Vector3D &lb = screen_verts[tri.v2];
        const Vector3D &lc = screen_verts[tri.v3];
        if (isLight) {
          fill_triangle<false>(&la, &lb, &lc, pixel_buffer, z_buffer, objColor);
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

        fill_triangle<true>(&la, &lb, &lc, pixel_buffer, z_buffer, objColor,
                            faceShadowBias);
      }
      if (ctx.showOutlines) {
        if (!Screenshot) {
          for (const auto &edge : mesh.edges) {
            draw_line_3d(world_verts[edge.v1], world_verts[edge.v2],
                         viewProjection, pixel_buffer, z_buffer,
                         dot_wireframe_color, true);
          }
        }
      }
    }

    // back to imgui
    if (Screenshot) {
      saveScreenshot(getTimestampFilename(), pixel_buffer, WIDTH, HEIGHT);
    }
    if (ctx.showUI) {
      ImGui::Render();
      renderImGuiToBuffer(ImGui::GetDrawData(), pixel_buffer, font_pixels,
                          font_width, font_height);
    }
    int state = mfb_update_ex(window, pixel_buffer.data(), WIDTH, HEIGHT);
    if (state < 0 || !mfb_wait_sync(window))
      break;
  }
  ImGui::DestroyContext();
  return 0;
}
