#pragma once

#include "BattleshipTypes.h"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace Battleship
{

struct Vertex3D
{
    float pos[3];
    float normal[3];
    float color[4];
};

struct MeshData
{
    std::vector<Vertex3D> vertices;
    std::vector<uint32_t> indices;
};

enum class EMeshAsset : uint8_t
{
    Carrier = 0,
    Battleship = 1,
    Cruiser = 2,
    Submarine = 3,
    Destroyer = 4,
    BuoyMarker = 5,
    Projectile = 6,
    ExplosionSphere = 7,
    Count = 8
};

class MeshLoader
{
public:
    MeshLoader() = default;

    void LoadAllMeshes();

    const MeshData& GetMesh(EMeshAsset asset) const;
    const MeshData& GetShipMesh(EShipType shipType) const;
    bool WasLoadedFromDisk(EMeshAsset asset) const;

    static bool LoadObjFromFile(const std::string& filePath, MeshData& outMesh);
    static MeshData BuildProceduralMesh(EMeshAsset asset);

    static void AppendBox(
        MeshData& mesh,
        float cx, float cy, float cz,
        float sx, float sy, float sz,
        float r, float g, float b, float a = 1.0f);

    static void AppendTaperedHull(
        MeshData& mesh,
        float lengthX,
        float widthZ,
        float bottomY,
        float deckY,
        float bowSharpness,
        float sternTaper,
        float r, float g, float b, float a = 1.0f);

    static void AppendCylinder(
        MeshData& mesh,
        float cx, float baseY, float cz,
        float radiusBottom, float radiusTop, float height,
        int segments,
        float r, float g, float b, float a = 1.0f);

    static void AppendSphere(
        MeshData& mesh,
        float cx, float cy, float cz,
        float rx, float ry, float rz,
        int stacks, int slices,
        float r, float g, float b, float a = 1.0f);

    static MeshData CreateFlatRingMesh(float innerRadius, float outerRadius, int segments);

private:
    static std::string ResolveMeshFilePath(const char* fileName);

    std::array<MeshData, static_cast<size_t>(EMeshAsset::Count)> meshes_{};
    std::array<bool, static_cast<size_t>(EMeshAsset::Count)> fromDisk_{};
};

} // namespace Battleship
