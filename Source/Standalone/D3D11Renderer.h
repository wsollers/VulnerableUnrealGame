#pragma once

#include "BattleshipGameLogic.h"
#include "MeshLoader.h"

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Battleship
{

struct Vec3
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct Color4
{
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
    float a = 1.0f;

    Color4() = default;
    Color4(float inR, float inG, float inB, float inA = 1.0f)
        : r(inR), g(inG), b(inB), a(inA)
    {
    }
};

struct Mat4
{
    float m[4][4]{};

    static Mat4 Identity();
    static Mat4 Scaling(float sx, float sy, float sz);
    static Mat4 RotationX(float rad);
    static Mat4 RotationY(float rad);
    static Mat4 RotationZ(float rad);
    static Mat4 Translation(float tx, float ty, float tz);
    static Mat4 LookAtLH(Vec3 eye, Vec3 target, Vec3 up);
    static Mat4 PerspectiveFovLH(float fovYRad, float aspect, float nearZ, float farZ);
    static Mat4 Multiply(const Mat4& a, const Mat4& b);
    static bool Invert(const Mat4& in, Mat4& out);
};

struct SceneRenderParams
{
    const BattleshipGameLogic* game = nullptr;
    uint8_t localSlot = 0;
    uint8_t selectedTargetSlot = 1;

    bool hasHoverCell = false;
    GridCoord hoverCell{0, 0};

    bool showPlacementGhost = false;
    bool placementGhostValid = false;
    EShipType placementShipType = EShipType::Carrier;
    EOrientation placementOrientation = EOrientation::Horizontal;
};

class D3D11Renderer
{
public:
    D3D11Renderer();
    ~D3D11Renderer();

    D3D11Renderer(const D3D11Renderer&) = delete;
    D3D11Renderer& operator=(const D3D11Renderer&) = delete;

    bool Initialize(HWND hwnd, int width, int height);
    void Shutdown();
    void Resize(int width, int height);

    int GetWidth() const { return width_; }
    int GetHeight() const { return height_; }
    bool IsUsingWarpAdapter() const { return usingWarp_; }

    void BeginFrame(float clearR = 0.035f, float clearG = 0.075f, float clearB = 0.145f);
    bool EndFrame(bool vsync = true);

    void UpdateAnimations(float dt);
    void ResetMatchVisuals();

    void TriggerShotAnimation(
        const ShotRecord& record,
        Vec3 boardCenterOffset,
        int boardWidth = STANDARD_GRID_SIZE,
        int boardHeight = STANDARD_GRID_SIZE,
        Vec3 launchOrigin = {0.0f, 0.8f, -6.5f});

    void TriggerExplosionEffect(Vec3 worldPos, float scale = 1.0f);
    void TriggerSplashEffect(Vec3 worldPos);
    void TriggerDemoSinkingShip(Vec3 worldPos, EShipType shipType, EOrientation orientation);

    void Render3DScene(const SceneRenderParams& params);

    void SetCameraOrbit(float yawRadians, float pitchRadians, float distance);
    void AdjustCameraOrbit(float deltaYaw, float deltaPitch, float deltaZoom);
    void ResetCameraForMode(EGameRuleMode mode, EMatchPhase phase, int sharedArenaSize = 14);

    bool ScreenToGridCell(
        int mouseX,
        int mouseY,
        Vec3 boardCenter,
        int gridWidth,
        int gridHeight,
        GridCoord& outCell) const;

    bool ProjectWorldToScreen(Vec3 worldPos, float& outScreenX, float& outScreenY) const;

    static Vec3 GridCellToWorld(Vec3 boardCenter, int gridWidth, int gridHeight, GridCoord cell, float y = 0.0f);
    static Vec3 ShipCenterToWorld(Vec3 boardCenter, int gridWidth, int gridHeight, const ShipInstance& ship, float y = 0.0f);
    static Vec3 GetLeftBoardCenter() { return {-6.8f, 0.0f, 0.0f}; }
    static Vec3 GetRightBoardCenter() { return {+6.8f, 0.0f, 0.0f}; }
    static Vec3 GetSingleBoardCenter() { return {0.0f, 0.0f, 0.0f}; }
    static Color4 GetPlayerSlotAccentColor(uint8_t slot, float alpha = 1.0f);

    void DrawRect2D(float x, float y, float w, float h, const Color4& color);
    void DrawBorderRect2D(float x, float y, float w, float h, float thickness, const Color4& color);
    void DrawText2D(float x, float y, float scale, const Color4& color, const std::string& text);
    bool DrawButton2D(int id, float x, float y, float w, float h, const std::string& label, bool hovered, bool active);
    float MeasureTextWidth(float scale, const std::string& text) const;
    void Flush2D();

private:
    struct GpuMesh
    {
        Microsoft::WRL::ComPtr<ID3D11Buffer> vb;
        Microsoft::WRL::ComPtr<ID3D11Buffer> ib;
        UINT indexCount = 0;
    };

    struct Vertex2D
    {
        float pos[2];
        float uv[2];
        float color[4];
    };

    struct alignas(16) PerObjectCBData
    {
        float World[16];
        float ViewProj[16];
        float TintColor[4];
        float PointLightPosAndRadius[4];
        float PointLightColorAndIntensity[4];
        float CameraPos[3];
        float TimeSeconds;
        float MaterialParams[4];
    };

    struct alignas(16) UIViewportCBData
    {
        float ViewportSize[2];
        float Padding[2];
    };

    struct ShellFlightAnim
    {
        Vec3 startPos;
        Vec3 targetPos;
        float elapsed = 0.0f;
        float duration = 0.35f;
        float arcHeight = 4.2f;
        float nextTrailTime = 0.0f;
        EShotOutcome outcome = EShotOutcome::Miss;
    };

    struct DebrisParticle
    {
        Vec3 pos;
        Vec3 vel;
        Vec3 rot;
        Vec3 rotVel;
        Color4 color;
        float size = 0.1f;
        float elapsed = 0.0f;
        float lifetime = 1.1f;
        bool isSplashDroplet = false;
        bool splashedSea = false;
    };

    struct SmokePuff
    {
        Vec3 pos;
        Vec3 vel;
        Color4 color;
        float startScale = 0.12f;
        float endScale = 0.45f;
        float elapsed = 0.0f;
        float lifetime = 0.85f;
    };

    struct ExplosionAnim
    {
        Vec3 pos;
        float elapsed = 0.0f;
        float duration = 1.4f;
        float scale = 1.0f;
    };

    struct WaterSplashAnim
    {
        Vec3 pos;
        float elapsed = 0.0f;
        float duration = 0.9f;
    };

    struct RippleRingAnim
    {
        Vec3 pos;
        Color4 color;
        float startRadius = 0.15f;
        float endRadius = 1.8f;
        float elapsed = 0.0f;
        float duration = 0.85f;
    };

    struct SinkingShipState
    {
        float elapsed = 0.0f;
        float rollSign = 1.0f;
        float pitchSign = 1.0f;
        int burstsTriggered = 0;
        float smokeTimer = 0.0f;
        bool initialized = false;
    };

    struct DemoSinkingVessel
    {
        Vec3 worldPos;
        EShipType type = EShipType::Cruiser;
        EOrientation orientation = EOrientation::Horizontal;
        SinkingShipState state;
        bool active = false;
    };

    bool CreateRenderTargetAndDepth(int width, int height);
    bool CompileShadersAndStates();
    bool CreateFontAtlasTexture();
    bool BuildSceneMeshes();
    bool UploadMesh(const MeshData& cpuMesh, GpuMesh& outGpu);

    void UpdateCameraMatrices();
    void DrawMesh3D(
        const GpuMesh& mesh,
        const Mat4& world,
        const Color4& tint,
        float isOcean = 0.0f,
        float emissiveBoost = 0.0f,
        float specPower = 32.0f,
        float specStrength = 0.35f,
        bool alphaBlend = false,
        bool depthWrite = true,
        bool cullBack = false);

    void RenderBoard3D(
        const BattleshipBoard& board,
        Vec3 boardCenter,
        uint8_t viewerSlot,
        bool isOwnIndividualBoard,
        bool isSharedArena,
        bool revealAll,
        const SectorBounds* highlightSector,
        const GridCoord* hoveredCell,
        bool hoverValidTarget,
        const std::vector<ShotRecord>& shotHistory);

    void RenderShipWithState(
        const ShipInstance& ship,
        Vec3 boardCenter,
        int gridW,
        int gridH,
        uint32_t shipKey,
        const Color4& baseTint,
        bool allowSinkingTrigger);

    void RenderBurningPlume(Vec3 cellWorld, uint32_t seedHash);
    void RenderActiveAnimations();
    void PushQuad2D(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, const Color4& color);

    int width_ = 1280;
    int height_ = 720;
    bool initialized_ = false;
    bool usingWarp_ = false;

    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> depthTex_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv_;

    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthReadWrite_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthReadOnly_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depthDisabled_;

    Microsoft::WRL::ComPtr<ID3D11BlendState> blendOpaque_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blendAlpha_;

    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterCullBack_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> rasterCullNone_;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs3D_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps3D_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout3D_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb3D_;

    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs2D_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps2D_;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> layout2D_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> cb2D_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> vb2D_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> fontTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> fontSrv_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> pointSampler_;

    MeshLoader meshLoader_;
    std::array<GpuMesh, static_cast<size_t>(EMeshAsset::Count)> assetGpuMeshes_{};
    GpuMesh oceanMesh_;
    GpuMesh unitBoxMesh_;
    GpuMesh unitCylinderMesh_;
    GpuMesh flatRingMesh_;

    float timeSeconds_ = 0.0f;
    float camYaw_ = 0.0f;
    float camPitch_ = 0.88f;
    float camDistance_ = 22.5f;
    Vec3 camTarget_{0.0f, 0.0f, 0.0f};
    Vec3 camEye_{0.0f, 14.0f, -16.0f};
    Mat4 viewProj_{};
    Mat4 invViewProj_{};

    float shakeTimer_ = 0.0f;
    float shakeMagnitude_ = 0.0f;
    Vec3 activePointLightPos_{0.0f, 2.0f, 0.0f};
    float activePointLightRadius_ = 0.0f;
    Vec3 activePointLightColor_{1.0f, 0.52f, 0.12f};
    float activePointLightIntensity_ = 0.0f;

    uint32_t fxRng_ = 0xC0FFEE11u;
    std::vector<ShellFlightAnim> activeShells_;
    std::vector<ExplosionAnim> activeExplosions_;
    std::vector<WaterSplashAnim> activeSplashes_;
    std::vector<RippleRingAnim> activeRipples_;
    std::vector<DebrisParticle> activeDebris_;
    std::vector<SmokePuff> activeSmoke_;
    std::map<uint32_t, SinkingShipState> sinkingShips_;
    DemoSinkingVessel demoSinking_;

    std::vector<Vertex2D> batch2D_;
    static constexpr size_t MAX_2D_VERTICES = 24576;
};

} // namespace Battleship
