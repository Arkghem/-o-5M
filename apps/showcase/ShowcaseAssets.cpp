#include "ShowcaseAssets.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

#include <glm/gtc/matrix_transform.hpp>

#include "Renderer/O5MMaterialLibrary.h"
#include "Resources/O5MResourceManager.h"
#include "Scene/O5MEntity.h"
#include "Scene/O5MMeshComponent.h"
#include "Scene/O5MTransformComponent.h"
#include "Scene/O5MWorld.h"

namespace showcase {

namespace {

using Vertex = O5MMeshResource::Vertex;

Vertex vertex(const glm::vec3& position, const glm::vec3& normal, const glm::vec2& uv) {
    Vertex v{};
    v.m_pos = position;
    v.m_color = glm::vec3(1.0f);
    v.m_norm = glm::vec4(glm::normalize(normal), 0.0f);
    v.m_tangent = glm::vec3(0.0f);
    v.m_texCoord = uv;
    return v;
}

struct Geometry {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;

    void quad(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
              const glm::vec3& normal, const glm::vec2& uv0, const glm::vec2& uv1,
              const glm::vec2& uv2, const glm::vec2& uv3) {
        const uint32_t base = static_cast<uint32_t>(vertices.size());
        vertices.push_back(vertex(p0, normal, uv0));
        vertices.push_back(vertex(p1, normal, uv1));
        vertices.push_back(vertex(p2, normal, uv2));
        vertices.push_back(vertex(p3, normal, uv3));
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }

    void append(const Geometry& other, const float yOffset = 0.0f) {
        const uint32_t base = static_cast<uint32_t>(vertices.size());
        for (Vertex v : other.vertices) {
            v.m_pos.y += yOffset;
            vertices.push_back(v);
        }
        for (const uint32_t index : other.indices)
            indices.push_back(base + index);
    }
};

Geometry boxGeometry(const glm::vec3& size, const float uvPerMeter) {
    Geometry g;
    const glm::vec3 half = size * 0.5f;
    const auto face = [&](const glm::vec3& center, const glm::vec3& right, const glm::vec3& up,
                          const glm::vec3& normal, const float halfRight, const float halfUp) {
        const float w = 2.0f * halfRight * uvPerMeter;
        const float h = 2.0f * halfUp * uvPerMeter;
        g.quad(center - right * halfRight - up * halfUp, center + right * halfRight - up * halfUp,
               center + right * halfRight + up * halfUp, center - right * halfRight + up * halfUp,
               normal, {0.0f, h}, {w, h}, {w, 0.0f}, {0.0f, 0.0f});
    };
    const glm::vec3 X(1.0f, 0.0f, 0.0f), Y(0.0f, 1.0f, 0.0f), Z(0.0f, 0.0f, 1.0f);
    face({half.x, 0, 0}, -Z, Y, X, half.z, half.y);
    face({-half.x, 0, 0}, Z, Y, -X, half.z, half.y);
    face({0, half.y, 0}, X, -Z, Y, half.x, half.z);
    face({0, -half.y, 0}, X, Z, -Y, half.x, half.z);
    face({0, 0, half.z}, X, Y, Z, half.x, half.y);
    face({0, 0, -half.z}, -X, Y, -Z, half.x, half.y);
    return g;
}

Geometry planeGeometry(const float sizeX, const float sizeZ, const float uvPerMeter) {
    Geometry g;
    const float hx = sizeX * 0.5f;
    const float hz = sizeZ * 0.5f;
    const float w = sizeX * uvPerMeter;
    const float h = sizeZ * uvPerMeter;
    g.quad({-hx, 0, hz}, {hx, 0, hz}, {hx, 0, -hz}, {-hx, 0, -hz}, {0, 1, 0}, {0, 0}, {w, 0}, {w, h},
           {0, h});
    return g;
}

Geometry cylinderGeometry(const float rBottom, const float rTop, const float height,
                          const int segments, const float uvPerMeter, const bool capped) {
    Geometry g;
    const float circumference = 2.0f * 3.14159265358979f * std::max(rBottom, rTop);
    for (int i = 0; i < segments; ++i) {
        const float a0 = 2.0f * 3.14159265358979f * static_cast<float>(i) / segments;
        const float a1 = 2.0f * 3.14159265358979f * static_cast<float>(i + 1) / segments;
        const glm::vec3 d0(std::cos(a0), 0.0f, std::sin(a0));
        const glm::vec3 d1(std::cos(a1), 0.0f, std::sin(a1));
        const glm::vec3 n0 = glm::normalize(glm::vec3(d0.x * height, rBottom - rTop, d0.z * height));
        const glm::vec3 n1 = glm::normalize(glm::vec3(d1.x * height, rBottom - rTop, d1.z * height));
        const float u0 = static_cast<float>(i) / segments * circumference * uvPerMeter;
        const float u1 = static_cast<float>(i + 1) / segments * circumference * uvPerMeter;
        const float v0 = 0.0f;
        const float v1 = height * uvPerMeter;
        const uint32_t base = static_cast<uint32_t>(g.vertices.size());
        g.vertices.push_back(vertex(d0 * rBottom, n0, {u0, v0}));
        g.vertices.push_back(vertex(d0 * rTop + glm::vec3(0, height, 0), n0, {u0, v1}));
        g.vertices.push_back(vertex(d1 * rTop + glm::vec3(0, height, 0), n1, {u1, v1}));
        g.vertices.push_back(vertex(d1 * rBottom, n1, {u1, v0}));
        g.indices.insert(g.indices.end(),
                         {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    if (capped) {
        const glm::vec3 topCenter(0, height, 0);
        for (int i = 0; i < segments; ++i) {
            const float a0 = 2.0f * 3.14159265358979f * static_cast<float>(i) / segments;
            const float a1 = 2.0f * 3.14159265358979f * static_cast<float>(i + 1) / segments;
            const glm::vec3 p0(std::cos(a0) * rTop, height, std::sin(a0) * rTop);
            const glm::vec3 p1(std::cos(a1) * rTop, height, std::sin(a1) * rTop);
            const uint32_t b = static_cast<uint32_t>(g.vertices.size());
            g.vertices.push_back(vertex(topCenter, {0, 1, 0}, {0, 0}));
            g.vertices.push_back(vertex(p1, {0, 1, 0}, {p1.x * uvPerMeter, p1.z * uvPerMeter}));
            g.vertices.push_back(vertex(p0, {0, 1, 0}, {p0.x * uvPerMeter, p0.z * uvPerMeter}));
            g.indices.insert(g.indices.end(), {b, b + 1, b + 2});
        }
        for (int i = 0; i < segments; ++i) {
            const float a0 = 2.0f * 3.14159265358979f * static_cast<float>(i) / segments;
            const float a1 = 2.0f * 3.14159265358979f * static_cast<float>(i + 1) / segments;
            const glm::vec3 p0(std::cos(a0) * rBottom, 0.0f, std::sin(a0) * rBottom);
            const glm::vec3 p1(std::cos(a1) * rBottom, 0.0f, std::sin(a1) * rBottom);
            const uint32_t b = static_cast<uint32_t>(g.vertices.size());
            g.vertices.push_back(vertex({0, 0, 0}, {0, -1, 0}, {0, 0}));
            g.vertices.push_back(vertex(p0, {0, -1, 0}, {p0.x * uvPerMeter, p0.z * uvPerMeter}));
            g.vertices.push_back(vertex(p1, {0, -1, 0}, {p1.x * uvPerMeter, p1.z * uvPerMeter}));
            g.indices.insert(g.indices.end(), {b, b + 1, b + 2});
        }
    }
    return g;
}

Geometry ringGeometry(const float innerRadius, const float outerRadius, const float height,
                      const int segments, const float uvPerMeter) {
    Geometry g;
    const float PI2 = 6.28318530717959f;
    // outer wall
    g.append(cylinderGeometry(outerRadius, outerRadius, height, segments, uvPerMeter, false));
    // inner wall (reverse winding)
    for (int i = 0; i < segments; ++i) {
        const float a0 = PI2 * static_cast<float>(i) / segments;
        const float a1 = PI2 * static_cast<float>(i + 1) / segments;
        const glm::vec3 d0(std::cos(a0), 0, std::sin(a0));
        const glm::vec3 d1(std::cos(a1), 0, std::sin(a1));
        const glm::vec3 n0 = -d0;
        const glm::vec3 n1 = -d1;
        const uint32_t b = static_cast<uint32_t>(g.vertices.size());
        g.vertices.push_back(vertex(d0 * innerRadius, n0, {0, 0}));
        g.vertices.push_back(vertex(d1 * innerRadius, n1, {1, 0}));
        g.vertices.push_back(vertex(d1 * innerRadius + glm::vec3(0, height, 0), n1, {1, height * uvPerMeter}));
        g.vertices.push_back(vertex(d0 * innerRadius + glm::vec3(0, height, 0), n0, {0, height * uvPerMeter}));
        g.indices.insert(g.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    }
    // top and bottom annulus
    for (int i = 0; i < segments; ++i) {
        const float a0 = PI2 * static_cast<float>(i) / segments;
        const float a1 = PI2 * static_cast<float>(i + 1) / segments;
        const glm::vec3 i0(std::cos(a0) * innerRadius, height, std::sin(a0) * innerRadius);
        const glm::vec3 i1(std::cos(a1) * innerRadius, height, std::sin(a1) * innerRadius);
        const glm::vec3 o0(std::cos(a0) * outerRadius, height, std::sin(a0) * outerRadius);
        const glm::vec3 o1(std::cos(a1) * outerRadius, height, std::sin(a1) * outerRadius);
        g.quad(i0, i1, o1, o0, {0, 1, 0}, {i0.x * uvPerMeter, i0.z * uvPerMeter},
               {i1.x * uvPerMeter, i1.z * uvPerMeter}, {o1.x * uvPerMeter, o1.z * uvPerMeter},
               {o0.x * uvPerMeter, o0.z * uvPerMeter});
        const glm::vec3 bi0 = i0 - glm::vec3(0, height, 0);
        const glm::vec3 bi1 = i1 - glm::vec3(0, height, 0);
        const glm::vec3 bo0 = o0 - glm::vec3(0, height, 0);
        const glm::vec3 bo1 = o1 - glm::vec3(0, height, 0);
        g.quad(bi0, bo0, bo1, bi1, {0, -1, 0}, {bi0.x * uvPerMeter, bi0.z * uvPerMeter},
               {bo0.x * uvPerMeter, bo0.z * uvPerMeter}, {bo1.x * uvPerMeter, bo1.z * uvPerMeter},
               {bi1.x * uvPerMeter, bi1.z * uvPerMeter});
    }
    return g;
}

Geometry columnGeometry(const float radius, const float height, const float uvPerMeter) {
    Geometry g;
    const float h = height;
    // square plinth (0 .. 3.5 % of the height)
    {
        Geometry box = boxGeometry({radius * 2.8f, h * 0.035f, radius * 2.8f}, uvPerMeter);
        g.append(box, 0.0f);
    }
    // base torus (3.5 .. 7 %)
    g.append(cylinderGeometry(radius * 1.34f, radius * 1.18f, h * 0.035f, 24, uvPerMeter, true),
             h * 0.035f);
    // shaft with a slight taper (7 .. 91 %)
    g.append(cylinderGeometry(radius * 1.02f, radius * 0.86f, h * 0.84f, 24, uvPerMeter, false),
             h * 0.07f);
    // capital necking (91 .. 94.5 %)
    g.append(cylinderGeometry(radius * 1.02f, radius * 1.30f, h * 0.035f, 24, uvPerMeter, true),
             h * 0.91f);
    // abacus (94.5 .. 100 %)
    {
        Geometry box = boxGeometry({radius * 2.5f, h * 0.055f, radius * 2.5f}, uvPerMeter);
        g.append(box, h * 0.945f);
    }
    return g;
}

Geometry archWallGeometry(const float width, const float height, const float springHeight,
                          const float radius, const float thickness, const float uvPerMeter) {
    Geometry g;
    const float hw = width * 0.5f;
    const float hz = thickness * 0.5f;
    const glm::vec3 front(0, 0, hz);
    const glm::vec3 back(0, 0, -hz);

    const auto addFrontBack = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                                  const glm::vec3& d) {
        // a,b,c,d in XY plane, CCW seen from +Z.
        const uint32_t bf = static_cast<uint32_t>(g.vertices.size());
        g.vertices.push_back(vertex(a + front, {0, 0, 1}, {a.x * uvPerMeter, a.y * uvPerMeter}));
        g.vertices.push_back(vertex(b + front, {0, 0, 1}, {b.x * uvPerMeter, b.y * uvPerMeter}));
        g.vertices.push_back(vertex(c + front, {0, 0, 1}, {c.x * uvPerMeter, c.y * uvPerMeter}));
        g.vertices.push_back(vertex(d + front, {0, 0, 1}, {d.x * uvPerMeter, d.y * uvPerMeter}));
        g.indices.insert(g.indices.end(), {bf, bf + 1, bf + 2, bf, bf + 2, bf + 3});
        const uint32_t bb = static_cast<uint32_t>(g.vertices.size());
        g.vertices.push_back(vertex(a + back, {0, 0, -1}, {-a.x * uvPerMeter, a.y * uvPerMeter}));
        g.vertices.push_back(vertex(d + back, {0, 0, -1}, {-d.x * uvPerMeter, d.y * uvPerMeter}));
        g.vertices.push_back(vertex(c + back, {0, 0, -1}, {-c.x * uvPerMeter, c.y * uvPerMeter}));
        g.vertices.push_back(vertex(b + back, {0, 0, -1}, {-b.x * uvPerMeter, b.y * uvPerMeter}));
        g.indices.insert(g.indices.end(), {bb, bb + 1, bb + 2, bb, bb + 2, bb + 3});
    };

    // Side piers: [-hw, -R] and [R, hw] from the floor to the top.
    addFrontBack({-hw, 0, 0}, {-radius, 0, 0}, {-radius, height, 0}, {-hw, height, 0});
    addFrontBack({radius, 0, 0}, {hw, 0, 0}, {hw, height, 0}, {radius, height, 0});

    // Arch spandrel: radial fan between the arch intrados and the top/side
    // rectangle boundary.
    constexpr int kSegments = 28;
    const glm::vec2 center(0.0f, springHeight);
    for (int i = 0; i < kSegments; ++i) {
        const float t0 = 3.14159265358979f * static_cast<float>(i) / kSegments;
        const float t1 = 3.14159265358979f * static_cast<float>(i + 1) / kSegments;
        const auto innerPoint = [&](const float t) {
            return glm::vec3(center.x + radius * std::cos(t), center.y + radius * std::sin(t), 0);
        };
        const auto outerPoint = [&](const float t) {
            const float c = std::cos(t);
            const float s = std::sin(t);
            float dist = (height - springHeight) / std::max(s, 1e-4f);
            if (std::abs(c) > 1e-4f)
                dist = std::min(dist, hw / std::abs(c));
            return glm::vec3(center.x + dist * c, center.y + dist * s, 0);
        };
        const glm::vec3 i0 = innerPoint(t0), i1 = innerPoint(t1);
        const glm::vec3 o0 = outerPoint(t0), o1 = outerPoint(t1);
        addFrontBack(i0, o0, o1, i1);
    }

    const auto addEdge = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                             const glm::vec3& d, const glm::vec3& normal) {
        const uint32_t base = static_cast<uint32_t>(g.vertices.size());
        g.vertices.push_back(vertex(a, normal, {a.x * uvPerMeter + a.z * uvPerMeter, a.y * uvPerMeter}));
        g.vertices.push_back(vertex(b, normal, {b.x * uvPerMeter + b.z * uvPerMeter, b.y * uvPerMeter}));
        g.vertices.push_back(vertex(c, normal, {c.x * uvPerMeter + c.z * uvPerMeter, c.y * uvPerMeter}));
        g.vertices.push_back(vertex(d, normal, {d.x * uvPerMeter + d.z * uvPerMeter, d.y * uvPerMeter}));
        g.indices.insert(g.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    };

    // Top edge (+Y).
    addEdge({-hw, height, hz}, {hw, height, hz}, {hw, height, -hz}, {-hw, height, -hz}, {0, 1, 0});
    // Left edge (-X).
    addEdge({-hw, 0, hz}, {-hw, height, hz}, {-hw, height, -hz}, {-hw, 0, -hz}, {-1, 0, 0});
    // Right edge (+X).
    addEdge({hw, height, hz}, {hw, height, -hz}, {hw, 0, -hz}, {hw, 0, hz}, {1, 0, 0});

    // Arch intrados (inner curve) and the two pier reveal faces.
    for (int i = 0; i < kSegments; ++i) {
        const float t0 = 3.14159265358979f * static_cast<float>(i) / kSegments;
        const float t1 = 3.14159265358979f * static_cast<float>(i + 1) / kSegments;
        const glm::vec3 p0(radius * std::cos(t0), springHeight + radius * std::sin(t0), 0);
        const glm::vec3 p1(radius * std::cos(t1), springHeight + radius * std::sin(t1), 0);
        const float tm = 0.5f * (t0 + t1);
        const glm::vec3 n(-std::cos(tm), -std::sin(tm), 0.0f);
        // front_i, front_{i+1}, back_{i+1}, back_i -> inward normal
        addEdge(p0 + front, p1 + front, p1 + back, p0 + back, n);
    }
    addEdge({-radius, 0, hz}, {-radius, 0, -hz}, {-radius, springHeight, -hz},
            {-radius, springHeight, hz}, {1, 0, 0});
    addEdge({radius, springHeight, hz}, {radius, springHeight, -hz}, {radius, 0, -hz},
            {radius, 0, hz}, {-1, 0, 0});
    return g;
}

Geometry sphereGeometry(const float radius, const int rings, const int segments,
                        const float uvPerMeter) {
    Geometry g;
    const float PI = 3.14159265358979f;
    for (int i = 0; i < rings; ++i) {
        const float lat0 = -0.5f * PI + PI * static_cast<float>(i) / rings;
        const float lat1 = -0.5f * PI + PI * static_cast<float>(i + 1) / rings;
        for (int j = 0; j < segments; ++j) {
            const float lon0 = 2.0f * PI * static_cast<float>(j) / segments;
            const float lon1 = 2.0f * PI * static_cast<float>(j + 1) / segments;
            const auto point = [&](const float lat, const float lon) {
                return glm::vec3(radius * std::cos(lat) * std::cos(lon),
                                 radius * std::sin(lat),
                                 radius * std::cos(lat) * std::sin(lon));
            };
            const glm::vec3 a = point(lat0, lon0);
            const glm::vec3 b = point(lat0, lon1);
            const glm::vec3 c = point(lat1, lon1);
            const glm::vec3 d = point(lat1, lon0);
            const auto uvOf = [&](const glm::vec3& p, const float lon, const float lat) {
                return glm::vec2(lon * radius * uvPerMeter, lat * radius * uvPerMeter);
            };
            const uint32_t base = static_cast<uint32_t>(g.vertices.size());
            g.vertices.push_back(vertex(a, a, uvOf(a, lon0, lat0)));
            g.vertices.push_back(vertex(b, b, uvOf(b, lon1, lat0)));
            g.vertices.push_back(vertex(c, c, uvOf(c, lon1, lat1)));
            g.vertices.push_back(vertex(d, d, uvOf(d, lon0, lat1)));
            // outward winding: (a, d, c) and (a, c, b)
            g.indices.insert(g.indices.end(), {base, base + 3, base + 2, base, base + 2, base + 1});
        }
    }
    return g;
}

std::vector<uint8_t> readBinaryFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
        throw std::runtime_error("showcase: cannot open " + path);
    const std::streamoff size = in.tellg();
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    in.seekg(0);
    if (size > 0)
        in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!in)
        throw std::runtime_error("showcase: cannot read " + path);
    return bytes;
}

} // namespace

glm::mat4 makeTransform(const glm::vec3& position, const float yawDegrees,
                        const glm::vec3& eulerDegrees, const glm::vec3& scale) {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), position);
    m = glm::rotate(m, glm::radians(yawDegrees), glm::vec3(0.0f, 1.0f, 0.0f));
    if (eulerDegrees.x != 0.0f)
        m = glm::rotate(m, glm::radians(eulerDegrees.x), glm::vec3(1.0f, 0.0f, 0.0f));
    if (eulerDegrees.y != 0.0f)
        m = glm::rotate(m, glm::radians(eulerDegrees.y), glm::vec3(0.0f, 1.0f, 0.0f));
    if (eulerDegrees.z != 0.0f)
        m = glm::rotate(m, glm::radians(eulerDegrees.z), glm::vec3(0.0f, 0.0f, 1.0f));
    m = glm::scale(m, scale);
    return m;
}

bool decomposeTransform(const glm::mat4& matrix, glm::vec3& position, glm::quat& rotation,
                        glm::vec3& scale) {
    const glm::vec3 xAxis = glm::vec3(matrix[0]);
    const glm::vec3 yAxis = glm::vec3(matrix[1]);
    const glm::vec3 zAxis = glm::vec3(matrix[2]);
    scale = glm::vec3(glm::length(xAxis), glm::length(yAxis), glm::length(zAxis));
    if (scale.x <= 1e-8f || scale.y <= 1e-8f || scale.z <= 1e-8f)
        return false;
    position = glm::vec3(matrix[3]);
    const glm::mat3 basis(xAxis / scale.x, yAxis / scale.y, zAxis / scale.z);
    rotation = glm::quat_cast(basis);
    return true;
}

Builder::Builder(O5MApplication& app) : m_app(app) {}

std::string Builder::assetPath(const std::string& rel) const {
    return m_app.config().assetRoot + "/" + rel;
}

std::string Builder::uniqueName(const std::string& prefix, const std::string& name) {
    return prefix + "/" + name + "#" + std::to_string(m_nameCounter++);
}

O5MResourceHandle<O5MTextureResource> Builder::loadTexture(const std::string& relPath,
                                                           const O5MTextureColorSpace colorSpace) {
    std::vector<uint8_t> bytes = readBinaryFile(assetPath(relPath));
    auto handle = O5MResourceManager::getInstance().create<O5MTextureResource>(
        uniqueName("showcase/tex", relPath), m_app.device(), colorSpace);
    handle->setData(std::move(bytes));
    if (!handle->load())
        throw std::runtime_error("showcase: failed to upload texture " + relPath);
    m_ownedIds.push_back(handle->getResourceId());
    return handle;
}

O5MResourceHandle<O5MMaterialResource> Builder::texturedMaterial(
    const std::string& name, const std::string& texId, const std::string& res,
    const float roughnessScale, const float metallicScale, const float normalScale,
    const glm::vec4& albedoFactor) {
    const std::string base = "showcase/textures/" + texId + "/" + texId + "_" + res;
    O5MMaterialResource::TextureSlots slots{};
    slots.baseColor = loadTexture(base + "_diff.jpg", O5MTextureColorSpace::Srgb);
    slots.metallicRoughness = loadTexture(base + "_arm.jpg", O5MTextureColorSpace::Linear);
    slots.normal = loadTexture(base + "_nor_gl.jpg", O5MTextureColorSpace::Linear);
    slots.occlusion = slots.metallicRoughness;   // ARM: R = AO, G = roughness, B = metallic

    O5MMaterialResource::MaterialParamsGLSL params{};
    params.albedoFactor = albedoFactor;
    params.mrFactor = glm::vec4(metallicScale, roughnessScale, 0.0f, 0.0f);
    params.emissiveFactor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    params.flags = glm::vec4(0.0f, 0.5f, normalScale, 1.0f);
    auto material = m_app.materials().create(uniqueName("showcase/mat", name), params, slots);
    m_ownedIds.push_back(material->getResourceId());
    return material;
}

O5MResourceHandle<O5MMaterialResource> Builder::flatMaterial(const std::string& name,
                                                             const glm::vec4& albedo,
                                                             const float metallic,
                                                             const float roughness,
                                                             const glm::vec3& emissive,
                                                             const float emissiveStrength) {
    O5MMaterialResource::MaterialParamsGLSL params{};
    params.albedoFactor = albedo;
    params.mrFactor = glm::vec4(metallic, roughness, 0.0f, 0.0f);
    params.emissiveFactor = glm::vec4(emissive, emissiveStrength);
    params.flags = glm::vec4(0.0f, 0.5f, 1.0f, 1.0f);
    auto material = m_app.materials().create(uniqueName("showcase/mat", name), params);
    m_ownedIds.push_back(material->getResourceId());
    return material;
}

void Builder::setRoughnessScale(const O5MResourceHandle<O5MMaterialResource>& material,
                                const float scale) {
    if (!material)
        return;
    O5MMaterialResource::MaterialParamsGLSL params = material->getMaterialParams();
    params.mrFactor.y = std::clamp(params.mrFactor.y * scale, 0.0f, 1.0f);
    material->setMaterialParams(params);
}

void Builder::setEmissive(const O5MResourceHandle<O5MMaterialResource>& material,
                          const glm::vec3& color, const float strength) {
    if (!material)
        return;
    O5MMaterialResource::MaterialParamsGLSL params = material->getMaterialParams();
    params.emissiveFactor = glm::vec4(color, strength);
    material->setMaterialParams(params);
}

O5MResourceHandle<O5MMeshResource> Builder::createMesh(const std::string& name,
                                                       std::vector<Vertex> vertices,
                                                       std::vector<uint32_t> indices) {
    auto handle = O5MResourceManager::getInstance().create<O5MMeshResource>(
        uniqueName("showcase/mesh", name), m_app.device());
    O5MMeshResource::MeshGeometry geometry;
    geometry.vertices = std::move(vertices);
    geometry.indices = std::move(indices);
    handle->setGeometry(std::move(geometry));
    if (!handle->load())
        throw std::runtime_error("showcase: failed to upload mesh " + name);
    m_ownedIds.push_back(handle->getResourceId());
    return handle;
}

void Builder::releaseResources(void) {
    O5MResourceManager& manager = O5MResourceManager::getInstance();
    for (auto it = m_ownedIds.rbegin(); it != m_ownedIds.rend(); ++it)
        manager.release(*it);
    m_ownedIds.clear();
}

O5MResourceHandle<O5MMeshResource> Builder::makeBox(const std::string& name,
                                                    const glm::vec3& size,
                                                    const float uvPerMeter) {
    Geometry g = boxGeometry(size, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makePlane(const std::string& name, const float sizeX,
                                                      const float sizeZ,
                                                      const float uvPerMeter) {
    Geometry g = planeGeometry(sizeX, sizeZ, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makeCylinder(const std::string& name,
                                                         const float radiusBottom,
                                                         const float radiusTop, const float height,
                                                         const int segments,
                                                         const float uvPerMeter, const bool capped) {
    Geometry g = cylinderGeometry(radiusBottom, radiusTop, height, segments, uvPerMeter, capped);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makeRing(const std::string& name,
                                                     const float innerRadius,
                                                     const float outerRadius, const float height,
                                                     const int segments,
                                                     const float uvPerMeter) {
    Geometry g = ringGeometry(innerRadius, outerRadius, height, segments, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makeColumn(const std::string& name, const float radius,
                                                       const float height,
                                                       const float uvPerMeter) {
    Geometry g = columnGeometry(radius, height, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makeArchWall(const std::string& name,
                                                         const float width, const float height,
                                                         const float springHeight,
                                                         const float radius, const float thickness,
                                                         const float uvPerMeter) {
    Geometry g = archWallGeometry(width, height, springHeight, radius, thickness, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MResourceHandle<O5MMeshResource> Builder::makeSphere(const std::string& name, const float radius,
                                                       const int rings, const int segments,
                                                       const float uvPerMeter) {
    Geometry g = sphereGeometry(radius, rings, segments, uvPerMeter);
    return createMesh(name, std::move(g.vertices), std::move(g.indices));
}

O5MEntityHandle Builder::spawn(const O5MResourceHandle<O5MMeshResource>& mesh,
                               const O5MResourceHandle<O5MMaterialResource>& material,
                               const glm::vec3& position, const float yawDegrees,
                               const glm::vec3& eulerDegrees, const glm::vec3& scale) {
    return spawnMatrix(mesh, material, makeTransform(position, yawDegrees, eulerDegrees, scale));
}

O5MEntityHandle Builder::spawnMatrix(const O5MResourceHandle<O5MMeshResource>& mesh,
                                     const O5MResourceHandle<O5MMaterialResource>& material,
                                     const glm::mat4& world) {
    const O5MEntityHandle handle = m_app.world().createEntity("showcase-entity");
    O5MEntity* entity = m_app.world().getEntity(handle);
    glm::vec3 position, scale;
    glm::quat rotation;
    if (decomposeTransform(world, position, rotation, scale)) {
        O5MTransformComponent* transform = entity->addComponent<O5MTransformComponent>();
        transform->setPosition(position);
        transform->setRotation(rotation);
        transform->setScale(scale);
    }
    entity->addComponent<O5MMeshComponent>(mesh, material);
    ++m_entityCount;
    return handle;
}

const O5MModel& Builder::loadModel(const std::string& name) {
    const auto found = m_models.find(name);
    if (found != m_models.end())
        return *found->second;
    const O5MModel& model = m_app.models().load("showcase/models/" + name + ".glb");
    for (const O5MEntityHandle handle : model.entities) {
        if (O5MEntity* entity = m_app.world().getEntity(handle)) {
            if (O5MMeshComponent* mesh = entity->getComponent<O5MMeshComponent>())
                mesh->setVisible(false);
        }
    }
    m_models.emplace(name, &model);
    return model;
}

void Builder::spawnModelMatrix(const O5MModel& model, const glm::mat4& world,
                               const O5MResourceHandle<O5MMaterialResource>& overrideMaterial) {
    if (model.asset == nullptr)
        return;
    for (const O5MModelPart& part : model.asset->parts()) {
        if (!part.mesh)
            continue;
        spawnMatrix(part.mesh, overrideMaterial, world * part.worldTransform);
    }
}

void Builder::spawnModel(const O5MModel& model, const glm::vec3& position, const float yawDegrees,
                         const float scale,
                         const O5MResourceHandle<O5MMaterialResource>& overrideMaterial) {
    spawnModelMatrix(model, makeTransform(position, yawDegrees, glm::vec3(0.0f),
                                          glm::vec3(scale)),
                     overrideMaterial);
}

void Builder::computeModelBounds(const O5MModel& model, glm::vec3& outMin, glm::vec3& outMax) {
    outMin = glm::vec3(std::numeric_limits<float>::max());
    outMax = glm::vec3(std::numeric_limits<float>::lowest());
    if (model.asset == nullptr)
        return;
    for (const O5MModelPart& part : model.asset->parts()) {
        const O5MMeshResource* mesh = part.mesh.get();
        if (mesh == nullptr)
            continue;
        const glm::vec4 sphere = mesh->getBoundsSphere();
        for (int i = 0; i < 8; ++i) {
            const glm::vec3 corner = glm::vec3(sphere) +
                                     glm::vec3((i & 1) ? sphere.w : -sphere.w,
                                               (i & 2) ? sphere.w : -sphere.w,
                                               (i & 4) ? sphere.w : -sphere.w);
            const glm::vec3 world = glm::vec3(part.worldTransform * glm::vec4(corner, 1.0f));
            outMin = glm::min(outMin, world);
            outMax = glm::max(outMax, world);
        }
    }
}

O5MResourceHandle<O5MMaterialResource> Builder::findMaterial(const O5MModel& model,
                                                             const std::string& needle) {
    if (model.asset == nullptr)
        return {};
    for (const auto& material : model.asset->materials()) {
        if (material && material->getName().find(needle) != std::string::npos)
            return material;
    }
    return {};
}

void Builder::addPointLight(const glm::vec3& position, const glm::vec3& color,
                            const float intensity, const float range) {
    O5MPointLight light{};
    light.positionRadius = glm::vec4(position, 0.0f);
    light.colorIntensity = glm::vec4(color, intensity);
    light.cullParams = glm::vec4(range, 0.0f, 0.0f, 0.0f);
    m_app.lights().points.push_back(light);
}

void Builder::addAreaLight(const glm::vec3& center, const glm::vec3& axisX,
                           const glm::vec3& axisY, const float width, const float height,
                           const glm::vec3& color, const float intensity, const bool twoSided) {
    m_app.lights().areas.push_back(
        makeRectAreaLight(center, axisX, axisY, width, height, color, intensity, twoSided));
}

} // namespace showcase
