#include "MeshLoader.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace Battleship
{

namespace
{
constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717958647692f;

struct Float3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Float3 Sub3(Float3 a, Float3 b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

Float3 Cross3(Float3 a, Float3 b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

Float3 Normalize3(Float3 v)
{
    float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (lenSq < 1e-12f)
    {
        return {0.0f, 1.0f, 0.0f};
    }
    float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

const char* GetAssetFileName(EMeshAsset asset)
{
    switch (asset)
    {
    case EMeshAsset::Carrier:         return "Carrier.obj";
    case EMeshAsset::Battleship:      return "Battleship.obj";
    case EMeshAsset::Cruiser:         return "Cruiser.obj";
    case EMeshAsset::Submarine:       return "Submarine.obj";
    case EMeshAsset::Destroyer:       return "Destroyer.obj";
    case EMeshAsset::BuoyMarker:      return "BuoyMarker.obj";
    case EMeshAsset::Projectile:      return "Projectile.obj";
    case EMeshAsset::ExplosionSphere: return "ExplosionSphere.obj";
    default:                          return "Destroyer.obj";
    }
}

bool FileExistsReadable(const std::string& path)
{
    std::ifstream f(path);
    return f.good();
}

std::string GetExecutableDir()
{
    char modulePath[MAX_PATH]{};
    DWORD len = GetModuleFileNameA(nullptr, modulePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
    {
        return ".";
    }
    std::string full(modulePath, len);
    size_t pos = full.find_last_of("\\/");
    if (pos == std::string::npos)
    {
        return ".";
    }
    return full.substr(0, pos);
}

int ResolveObjIndex(int rawIdx, size_t count)
{
    if (rawIdx > 0)
    {
        int idx = rawIdx - 1;
        return (idx >= 0 && static_cast<size_t>(idx) < count) ? idx : -1;
    }
    if (rawIdx < 0)
    {
        int idx = static_cast<int>(count) + rawIdx;
        return (idx >= 0 && static_cast<size_t>(idx) < count) ? idx : -1;
    }
    return -1;
}

void ParseFaceCorner(const std::string& token, int& outPosIdx, int& outNormIdx)
{
    outPosIdx = 0;
    outNormIdx = 0;

    size_t s1 = token.find('/');
    if (s1 == std::string::npos)
    {
        outPosIdx = std::atoi(token.c_str());
        return;
    }

    outPosIdx = std::atoi(token.substr(0, s1).c_str());
    size_t s2 = token.find('/', s1 + 1);
    if (s2 != std::string::npos && s2 + 1 < token.size())
    {
        outNormIdx = std::atoi(token.substr(s2 + 1).c_str());
    }
}

void AddQuadWithComputedNormal(
    MeshData& mesh,
    Float3 p0, Float3 p1, Float3 p2, Float3 p3,
    float r, float g, float b, float a)
{
    Float3 n = Normalize3(Cross3(Sub3(p1, p0), Sub3(p2, p0)));
    uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{p0.x, p0.y, p0.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.vertices.push_back({{p1.x, p1.y, p1.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.vertices.push_back({{p2.x, p2.y, p2.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.vertices.push_back({{p3.x, p3.y, p3.z}, {n.x, n.y, n.z}, {r, g, b, a}});

    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 2);
    mesh.indices.push_back(base + 3);
}

void AddTriWithComputedNormal(
    MeshData& mesh,
    Float3 p0, Float3 p1, Float3 p2,
    float r, float g, float b, float a)
{
    Float3 n = Normalize3(Cross3(Sub3(p1, p0), Sub3(p2, p0)));
    uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
    mesh.vertices.push_back({{p0.x, p0.y, p0.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.vertices.push_back({{p1.x, p1.y, p1.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.vertices.push_back({{p2.x, p2.y, p2.z}, {n.x, n.y, n.z}, {r, g, b, a}});
    mesh.indices.push_back(base + 0);
    mesh.indices.push_back(base + 1);
    mesh.indices.push_back(base + 2);
}
} // namespace

void MeshLoader::LoadAllMeshes()
{
    for (size_t i = 0; i < static_cast<size_t>(EMeshAsset::Count); ++i)
    {
        EMeshAsset asset = static_cast<EMeshAsset>(i);
        std::string resolved = ResolveMeshFilePath(GetAssetFileName(asset));
        MeshData loaded;
        if (!resolved.empty() && LoadObjFromFile(resolved, loaded) && !loaded.vertices.empty() && !loaded.indices.empty())
        {
            meshes_[i] = std::move(loaded);
            fromDisk_[i] = true;
        }
        else
        {
            meshes_[i] = BuildProceduralMesh(asset);
            fromDisk_[i] = false;
        }
    }
}

const MeshData& MeshLoader::GetMesh(EMeshAsset asset) const
{
    size_t idx = static_cast<size_t>(asset);
    if (idx >= meshes_.size())
    {
        idx = static_cast<size_t>(EMeshAsset::Destroyer);
    }
    return meshes_[idx];
}

const MeshData& MeshLoader::GetShipMesh(EShipType shipType) const
{
    switch (shipType)
    {
    case EShipType::Carrier:    return GetMesh(EMeshAsset::Carrier);
    case EShipType::Battleship: return GetMesh(EMeshAsset::Battleship);
    case EShipType::Cruiser:    return GetMesh(EMeshAsset::Cruiser);
    case EShipType::Submarine:  return GetMesh(EMeshAsset::Submarine);
    case EShipType::Destroyer:
    default:                    return GetMesh(EMeshAsset::Destroyer);
    }
}

bool MeshLoader::WasLoadedFromDisk(EMeshAsset asset) const
{
    size_t idx = static_cast<size_t>(asset);
    return idx < fromDisk_.size() ? fromDisk_[idx] : false;
}

std::string MeshLoader::ResolveMeshFilePath(const char* fileName)
{
    const char* relPrefixes[] = {
        "Content\\Meshes\\",
        "..\\Content\\Meshes\\",
        "..\\..\\Content\\Meshes\\",
        "..\\..\\..\\Content\\Meshes\\"
    };

    for (const char* prefix : relPrefixes)
    {
        std::string candidate = std::string(prefix) + fileName;
        if (FileExistsReadable(candidate))
        {
            return candidate;
        }
    }

    std::string exeDir = GetExecutableDir();
    for (const char* prefix : relPrefixes)
    {
        std::string candidate = exeDir + "\\" + prefix + fileName;
        if (FileExistsReadable(candidate))
        {
            return candidate;
        }
    }

    return {};
}

bool MeshLoader::LoadObjFromFile(const std::string& filePath, MeshData& outMesh)
{
    std::ifstream file(filePath);
    if (!file.is_open())
    {
        return false;
    }

    outMesh.vertices.clear();
    outMesh.indices.clear();

    struct ColoredPos
    {
        Float3 p;
        float c[3]{1.0f, 1.0f, 1.0f};
    };

    std::vector<ColoredPos> positions;
    std::vector<Float3> normals;

    std::string line;
    while (std::getline(file, line))
    {
        if (line.empty() || line[0] == '#')
        {
            continue;
        }

        std::istringstream iss(line);
        std::string tag;
        iss >> tag;

        if (tag == "v")
        {
            ColoredPos cp{};
            if (iss >> cp.p.x >> cp.p.y >> cp.p.z)
            {
                float r = 1.0f, g = 1.0f, b = 1.0f;
                if (iss >> r >> g >> b)
                {
                    cp.c[0] = r;
                    cp.c[1] = g;
                    cp.c[2] = b;
                }
                positions.push_back(cp);
            }
        }
        else if (tag == "vn")
        {
            Float3 n{};
            if (iss >> n.x >> n.y >> n.z)
            {
                normals.push_back(Normalize3(n));
            }
        }
        else if (tag == "f")
        {
            struct CornerRef
            {
                int posIdx = -1;
                int normIdx = -1;
            };
            std::vector<CornerRef> polygon;
            std::string tok;
            while (iss >> tok)
            {
                int rawP = 0;
                int rawN = 0;
                ParseFaceCorner(tok, rawP, rawN);
                int pIdx = ResolveObjIndex(rawP, positions.size());
                int nIdx = (rawN != 0) ? ResolveObjIndex(rawN, normals.size()) : -1;
                if (pIdx >= 0)
                {
                    polygon.push_back({pIdx, nIdx});
                }
            }

            if (polygon.size() >= 3)
            {
                Float3 p0 = positions[polygon[0].posIdx].p;
                for (size_t k = 1; k + 1 < polygon.size(); ++k)
                {
                    Float3 p1 = positions[polygon[k].posIdx].p;
                    Float3 p2 = positions[polygon[k + 1].posIdx].p;
                    Float3 faceNorm = Normalize3(Cross3(Sub3(p1, p0), Sub3(p2, p0)));

                    const CornerRef tri[3] = {polygon[0], polygon[k], polygon[k + 1]};
                    for (int c = 0; c < 3; ++c)
                    {
                        const ColoredPos& cp = positions[tri[c].posIdx];
                        Float3 n = (tri[c].normIdx >= 0) ? normals[tri[c].normIdx] : faceNorm;
                        Vertex3D v{};
                        v.pos[0] = cp.p.x;
                        v.pos[1] = cp.p.y;
                        v.pos[2] = cp.p.z;
                        v.normal[0] = n.x;
                        v.normal[1] = n.y;
                        v.normal[2] = n.z;
                        v.color[0] = cp.c[0];
                        v.color[1] = cp.c[1];
                        v.color[2] = cp.c[2];
                        v.color[3] = 1.0f;

                        outMesh.indices.push_back(static_cast<uint32_t>(outMesh.vertices.size()));
                        outMesh.vertices.push_back(v);
                    }
                }
            }
        }
    }

    return !outMesh.vertices.empty() && !outMesh.indices.empty();
}

void MeshLoader::AppendBox(
    MeshData& mesh,
    float cx, float cy, float cz,
    float sx, float sy, float sz,
    float r, float g, float b, float a)
{
    float hx = sx * 0.5f;
    float hy = sy * 0.5f;
    float hz = sz * 0.5f;

    Float3 p000{cx - hx, cy - hy, cz - hz};
    Float3 p001{cx - hx, cy - hy, cz + hz};
    Float3 p010{cx - hx, cy + hy, cz - hz};
    Float3 p011{cx - hx, cy + hy, cz + hz};
    Float3 p100{cx + hx, cy - hy, cz - hz};
    Float3 p101{cx + hx, cy - hy, cz + hz};
    Float3 p110{cx + hx, cy + hy, cz - hz};
    Float3 p111{cx + hx, cy + hy, cz + hz};

    AddQuadWithComputedNormal(mesh, p010, p011, p111, p110, r, g, b, a);
    AddQuadWithComputedNormal(mesh, p001, p000, p100, p101, r * 0.7f, g * 0.7f, b * 0.7f, a);
    AddQuadWithComputedNormal(mesh, p100, p110, p111, p101, r * 0.92f, g * 0.92f, b * 0.92f, a);
    AddQuadWithComputedNormal(mesh, p001, p011, p010, p000, r * 0.88f, g * 0.88f, b * 0.88f, a);
    AddQuadWithComputedNormal(mesh, p000, p010, p110, p100, r * 0.95f, g * 0.95f, b * 0.95f, a);
    AddQuadWithComputedNormal(mesh, p101, p111, p011, p001, r * 0.95f, g * 0.95f, b * 0.95f, a);
}

void MeshLoader::AppendTaperedHull(
    MeshData& mesh,
    float lengthX,
    float widthZ,
    float bottomY,
    float deckY,
    float bowSharpness,
    float sternTaper,
    float r, float g, float b, float a)
{
    float halfL = lengthX * 0.5f;
    float halfW = widthZ * 0.5f;
    float bowStartX = halfL - bowSharpness;
    float sternStartX = -halfL + sternTaper;
    float keelW = halfW * 0.62f;

    Float3 bowTop{halfL, deckY + 0.04f, 0.0f};
    Float3 bowBot{halfL - bowSharpness * 0.28f, bottomY, 0.0f};

    Float3 midForeTopL{bowStartX, deckY, +halfW};
    Float3 midForeTopR{bowStartX, deckY, -halfW};
    Float3 midForeBotL{bowStartX, bottomY, +keelW};
    Float3 midForeBotR{bowStartX, bottomY, -keelW};

    Float3 midAftTopL{sternStartX, deckY, +halfW};
    Float3 midAftTopR{sternStartX, deckY, -halfW};
    Float3 midAftBotL{sternStartX, bottomY, +keelW};
    Float3 midAftBotR{sternStartX, bottomY, -keelW};

    Float3 sternTopL{-halfL, deckY, +halfW * 0.58f};
    Float3 sternTopR{-halfL, deckY, -halfW * 0.58f};
    Float3 sternBotL{-halfL + sternTaper * 0.2f, bottomY, +keelW * 0.45f};
    Float3 sternBotR{-halfL + sternTaper * 0.2f, bottomY, -keelW * 0.45f};

    AddTriWithComputedNormal(mesh, midForeTopR, midForeTopL, bowTop, r * 0.86f, g * 0.88f, b * 0.90f, a);
    AddQuadWithComputedNormal(mesh, midAftTopR, midAftTopL, midForeTopL, midForeTopR, r * 0.84f, g * 0.86f, b * 0.88f, a);
    AddQuadWithComputedNormal(mesh, sternTopR, sternTopL, midAftTopL, midAftTopR, r * 0.82f, g * 0.84f, b * 0.86f, a);

    AddQuadWithComputedNormal(mesh, bowBot, bowTop, midForeTopL, midForeBotL, r, g, b, a);
    AddQuadWithComputedNormal(mesh, midForeBotL, midForeTopL, midAftTopL, midAftBotL, r * 0.96f, g * 0.96f, b * 0.96f, a);
    AddQuadWithComputedNormal(mesh, midAftBotL, midAftTopL, sternTopL, sternBotL, r * 0.92f, g * 0.92f, b * 0.92f, a);

    AddQuadWithComputedNormal(mesh, midForeBotR, midForeTopR, bowTop, bowBot, r, g, b, a);
    AddQuadWithComputedNormal(mesh, midAftBotR, midAftTopR, midForeTopR, midForeBotR, r * 0.96f, g * 0.96f, b * 0.96f, a);
    AddQuadWithComputedNormal(mesh, sternBotR, sternTopR, midAftTopR, midAftBotR, r * 0.92f, g * 0.92f, b * 0.92f, a);

    AddQuadWithComputedNormal(mesh, sternBotL, sternTopL, sternTopR, sternBotR, r * 0.85f, g * 0.85f, b * 0.85f, a);
    AddQuadWithComputedNormal(mesh, midAftBotL, midForeBotL, midForeBotR, midAftBotR, r * 0.65f, g * 0.65f, b * 0.65f, a);
}

void MeshLoader::AppendCylinder(
    MeshData& mesh,
    float cx, float baseY, float cz,
    float radiusBottom, float radiusTop, float height,
    int segments,
    float r, float g, float b, float a)
{
    int segs = std::max(6, segments);
    float topY = baseY + height;

    for (int i = 0; i < segs; ++i)
    {
        float a0 = TWO_PI_F * static_cast<float>(i) / static_cast<float>(segs);
        float a1 = TWO_PI_F * static_cast<float>(i + 1) / static_cast<float>(segs);
        float c0 = std::cos(a0), s0 = std::sin(a0);
        float c1 = std::cos(a1), s1 = std::sin(a1);

        Float3 b0{cx + c0 * radiusBottom, baseY, cz + s0 * radiusBottom};
        Float3 b1{cx + c1 * radiusBottom, baseY, cz + s1 * radiusBottom};
        Float3 t0{cx + c0 * radiusTop, topY, cz + s0 * radiusTop};
        Float3 t1{cx + c1 * radiusTop, topY, cz + s1 * radiusTop};

        AddQuadWithComputedNormal(mesh, b0, t0, t1, b1, r, g, b, a);

        if (radiusTop > 1e-4f)
        {
            AddTriWithComputedNormal(mesh, {cx, topY, cz}, t1, t0, r * 1.04f, g * 1.04f, b * 1.04f, a);
        }
        if (radiusBottom > 1e-4f)
        {
            AddTriWithComputedNormal(mesh, {cx, baseY, cz}, b0, b1, r * 0.72f, g * 0.72f, b * 0.72f, a);
        }
    }
}

void MeshLoader::AppendSphere(
    MeshData& mesh,
    float cx, float cy, float cz,
    float rx, float ry, float rz,
    int stacks, int slices,
    float r, float g, float b, float a)
{
    int st = std::max(4, stacks);
    int sl = std::max(6, slices);
    uint32_t baseVertex = static_cast<uint32_t>(mesh.vertices.size());

    for (int i = 0; i <= st; ++i)
    {
        float phi = PI_F * static_cast<float>(i) / static_cast<float>(st);
        float sinPhi = std::sin(phi);
        float cosPhi = std::cos(phi);

        for (int j = 0; j <= sl; ++j)
        {
            float theta = TWO_PI_F * static_cast<float>(j) / static_cast<float>(sl);
            float cosTheta = std::cos(theta);
            float sinTheta = std::sin(theta);

            Float3 unit{sinPhi * cosTheta, cosPhi, sinPhi * sinTheta};
            Float3 norm = Normalize3({
                unit.x / std::max(0.01f, rx),
                unit.y / std::max(0.01f, ry),
                unit.z / std::max(0.01f, rz)
            });

            Vertex3D v{};
            v.pos[0] = cx + unit.x * rx;
            v.pos[1] = cy + unit.y * ry;
            v.pos[2] = cz + unit.z * rz;
            v.normal[0] = norm.x;
            v.normal[1] = norm.y;
            v.normal[2] = norm.z;
            v.color[0] = r;
            v.color[1] = g;
            v.color[2] = b;
            v.color[3] = a;
            mesh.vertices.push_back(v);
        }
    }

    int ringStride = sl + 1;
    for (int i = 0; i < st; ++i)
    {
        for (int j = 0; j < sl; ++j)
        {
            uint32_t i0 = baseVertex + static_cast<uint32_t>(i * ringStride + j);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = baseVertex + static_cast<uint32_t>((i + 1) * ringStride + j);
            uint32_t i3 = i2 + 1;

            mesh.indices.push_back(i0);
            mesh.indices.push_back(i1);
            mesh.indices.push_back(i2);

            mesh.indices.push_back(i1);
            mesh.indices.push_back(i3);
            mesh.indices.push_back(i2);
        }
    }
}

MeshData MeshLoader::CreateFlatRingMesh(float innerRadius, float outerRadius, int segments)
{
    MeshData mesh;
    int segs = std::max(12, segments);
    for (int i = 0; i < segs; ++i)
    {
        float a0 = TWO_PI_F * static_cast<float>(i) / static_cast<float>(segs);
        float a1 = TWO_PI_F * static_cast<float>(i + 1) / static_cast<float>(segs);
        float c0 = std::cos(a0), s0 = std::sin(a0);
        float c1 = std::cos(a1), s1 = std::sin(a1);

        uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
        mesh.vertices.push_back({{c0 * innerRadius, 0.0f, s0 * innerRadius}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}});
        mesh.vertices.push_back({{c0 * outerRadius, 0.0f, s0 * outerRadius}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}});
        mesh.vertices.push_back({{c1 * outerRadius, 0.0f, s1 * outerRadius}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}});
        mesh.vertices.push_back({{c1 * innerRadius, 0.0f, s1 * innerRadius}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}});

        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 1);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 0);
        mesh.indices.push_back(base + 2);
        mesh.indices.push_back(base + 3);
    }
    return mesh;
}

MeshData MeshLoader::BuildProceduralMesh(EMeshAsset asset)
{
    MeshData mesh;

    switch (asset)
    {
    case EMeshAsset::Carrier:
    {
        AppendTaperedHull(mesh, 4.92f, 0.74f, -0.18f, 0.24f, 0.85f, 0.45f, 0.78f, 0.82f, 0.86f);
        AppendBox(mesh, 0.0f, 0.28f, 0.03f, 4.86f, 0.08f, 0.88f, 0.48f, 0.52f, 0.57f);
        AppendBox(mesh, 0.0f, 0.325f, -0.02f, 4.55f, 0.015f, 0.06f, 0.95f, 0.95f, 0.88f);
        AppendBox(mesh, -0.55f, 0.52f, -0.31f, 0.95f, 0.42f, 0.22f, 0.86f, 0.89f, 0.93f);
        AppendBox(mesh, -0.50f, 0.82f, -0.31f, 0.32f, 0.26f, 0.14f, 0.92f, 0.94f, 0.97f);
        return mesh;
    }

    case EMeshAsset::Battleship:
    {
        AppendTaperedHull(mesh, 3.92f, 0.72f, -0.18f, 0.22f, 0.92f, 0.48f, 0.80f, 0.84f, 0.88f);
        AppendBox(mesh, -0.05f, 0.36f, 0.0f, 1.35f, 0.26f, 0.44f, 0.88f, 0.90f, 0.94f);
        AppendBox(mesh, 0.08f, 0.58f, 0.0f, 0.62f, 0.28f, 0.30f, 0.92f, 0.94f, 0.97f);
        AppendCylinder(mesh, -0.22f, 0.48f, 0.0f, 0.11f, 0.09f, 0.34f, 10, 0.62f, 0.65f, 0.70f);
        AppendCylinder(mesh, 1.02f, 0.22f, 0.0f, 0.20f, 0.17f, 0.14f, 10, 0.72f, 0.76f, 0.80f);
        AppendBox(mesh, 1.28f, 0.30f, -0.05f, 0.46f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        AppendBox(mesh, 1.28f, 0.30f, +0.05f, 0.46f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        AppendCylinder(mesh, -1.08f, 0.22f, 0.0f, 0.20f, 0.17f, 0.14f, 10, 0.72f, 0.76f, 0.80f);
        AppendBox(mesh, -1.34f, 0.30f, -0.05f, 0.46f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        AppendBox(mesh, -1.34f, 0.30f, +0.05f, 0.46f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        return mesh;
    }

    case EMeshAsset::Cruiser:
    {
        AppendTaperedHull(mesh, 2.92f, 0.64f, -0.16f, 0.20f, 0.82f, 0.38f, 0.80f, 0.84f, 0.89f);
        AppendBox(mesh, -0.05f, 0.34f, 0.0f, 0.95f, 0.24f, 0.36f, 0.88f, 0.91f, 0.95f);
        AppendBox(mesh, 0.05f, 0.56f, 0.0f, 0.32f, 0.26f, 0.20f, 0.92f, 0.94f, 0.98f);
        AppendCylinder(mesh, 0.78f, 0.20f, 0.0f, 0.15f, 0.13f, 0.12f, 10, 0.72f, 0.75f, 0.80f);
        AppendBox(mesh, 0.98f, 0.27f, 0.0f, 0.36f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        AppendCylinder(mesh, -0.82f, 0.20f, 0.0f, 0.15f, 0.13f, 0.12f, 10, 0.72f, 0.75f, 0.80f);
        AppendBox(mesh, -1.02f, 0.27f, 0.0f, 0.36f, 0.04f, 0.04f, 0.58f, 0.62f, 0.66f);
        return mesh;
    }

    case EMeshAsset::Submarine:
    {
        AppendSphere(mesh, 0.0f, 0.04f, 0.0f, 1.44f, 0.24f, 0.28f, 10, 16, 0.62f, 0.67f, 0.73f);
        AppendBox(mesh, 0.18f, 0.30f, 0.0f, 0.58f, 0.30f, 0.18f, 0.68f, 0.73f, 0.79f);
        AppendCylinder(mesh, 0.24f, 0.44f, 0.0f, 0.025f, 0.02f, 0.20f, 8, 0.85f, 0.88f, 0.92f);
        AppendBox(mesh, -1.25f, 0.06f, 0.0f, 0.22f, 0.32f, 0.04f, 0.58f, 0.63f, 0.69f);
        AppendBox(mesh, -1.25f, 0.06f, 0.0f, 0.20f, 0.04f, 0.42f, 0.58f, 0.63f, 0.69f);
        return mesh;
    }

    case EMeshAsset::Destroyer:
    {
        AppendTaperedHull(mesh, 1.92f, 0.56f, -0.15f, 0.18f, 0.68f, 0.28f, 0.82f, 0.86f, 0.90f);
        AppendBox(mesh, -0.08f, 0.30f, 0.0f, 0.62f, 0.22f, 0.30f, 0.90f, 0.92f, 0.96f);
        AppendCylinder(mesh, 0.46f, 0.18f, 0.0f, 0.12f, 0.10f, 0.10f, 8, 0.72f, 0.76f, 0.80f);
        AppendBox(mesh, 0.62f, 0.24f, 0.0f, 0.28f, 0.035f, 0.035f, 0.58f, 0.62f, 0.66f);
        return mesh;
    }

    case EMeshAsset::BuoyMarker:
    {
        AppendCylinder(mesh, 0.0f, -0.04f, 0.0f, 0.26f, 0.24f, 0.12f, 12, 0.88f, 0.88f, 0.90f);
        AppendCylinder(mesh, 0.0f, 0.08f, 0.0f, 0.15f, 0.06f, 0.34f, 10, 0.95f, 0.95f, 0.95f);
        AppendSphere(mesh, 0.0f, 0.46f, 0.0f, 0.09f, 0.09f, 0.09f, 8, 12, 1.0f, 1.0f, 1.0f);
        return mesh;
    }

    case EMeshAsset::Projectile:
    {
        AppendSphere(mesh, 0.0f, 0.0f, 0.0f, 0.26f, 0.08f, 0.08f, 8, 12, 0.95f, 0.85f, 0.45f);
        AppendBox(mesh, -0.20f, 0.0f, 0.0f, 0.12f, 0.16f, 0.03f, 0.75f, 0.68f, 0.42f);
        AppendBox(mesh, -0.20f, 0.0f, 0.0f, 0.12f, 0.03f, 0.16f, 0.75f, 0.68f, 0.42f);
        return mesh;
    }

    case EMeshAsset::ExplosionSphere:
    default:
    {
        AppendSphere(mesh, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 14, 18, 1.0f, 1.0f, 1.0f);
        return mesh;
    }
    }
}

} // namespace Battleship
