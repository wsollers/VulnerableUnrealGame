#include "D3D11Renderer.h"

#include <d3dcompiler.h>
#include <dxgi.h>

#ifdef DrawText
#undef DrawText
#endif
#ifdef near
#undef near
#endif
#ifdef far
#undef far
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Battleship
{

namespace
{
constexpr float PI_F = 3.14159265358979323846f;
constexpr float TWO_PI_F = 6.28318530717958647692f;

uint32_t NextFxRand(uint32_t& state)
{
    state = state * 1664525u + 1013904223u;
    return state;
}

float RandRange(uint32_t& state, float lo, float hi)
{
    float u = static_cast<float>((NextFxRand(state) >> 8) & 0xFFFFu) / 65535.0f;
    return lo + (hi - lo) * u;
}

Vec3 Add3(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 Sub3(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Scale3(Vec3 v, float s) { return {v.x * s, v.y * s, v.z * s}; }

float Dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Cross3(Vec3 a, Vec3 b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x
    };
}

Vec3 Normalize3(Vec3 v)
{
    float lenSq = Dot3(v, v);
    if (lenSq < 1e-10f)
    {
        return {0.0f, 1.0f, 0.0f};
    }
    float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

Color4 LerpColor(const Color4& a, const Color4& b, float t)
{
    float u = std::max(0.0f, std::min(1.0f, t));
    return Color4(
        a.r + (b.r - a.r) * u,
        a.g + (b.g - a.g) * u,
        a.b + (b.b - a.b) * u,
        a.a + (b.a - a.a) * u);
}

float SmoothStep01(float x)
{
    float t = std::max(0.0f, std::min(1.0f, x));
    return t * t * (3.0f - 2.0f * t);
}

static const uint64_t kFont8x8[95] = {
    0x0000000000000000ULL, // 32 ' '
    0x183C3C1818001800ULL, // 33 '!'
    0x6C6C240000000000ULL, // 34 '"'
    0x6C6CFE6CFE6C6C00ULL, // 35 '#'
    0x183E603C067C1800ULL, // 36 '$'
    0x00C6CC183066C600ULL, // 37 '%'
    0x386C3876DCCE7600ULL, // 38 '&'
    0x1818300000000000ULL, // 39 '''
    0x0C18303030180C00ULL, // 40 '('
    0x30180C0C0C183000ULL, // 41 ')'
    0x00663CFF3C660000ULL, // 42 '*'
    0x0018187E18180000ULL, // 43 '+'
    0x0000000000181830ULL, // 44 ','
    0x0000007E00000000ULL, // 45 '-'
    0x0000000000181800ULL, // 46 '.'
    0x060C183060C08000ULL, // 47 '/'
    0x3C666E7666663C00ULL, // 48 '0'
    0x1838181818187E00ULL, // 49 '1'
    0x3C66061C30667E00ULL, // 50 '2'
    0x3C66061C06663C00ULL, // 51 '3'
    0x1C3C6CCCFE0C1E00ULL, // 52 '4'
    0x7E607C0606663C00ULL, // 53 '5'
    0x3C607C6666663C00ULL, // 54 '6'
    0x7E66060C18181800ULL, // 55 '7'
    0x3C66663C66663C00ULL, // 56 '8'
    0x3C66663E060C3800ULL, // 57 '9'
    0x0018180000181800ULL, // 58 ':'
    0x0018180000181830ULL, // 59 ';'
    0x0C18306030180C00ULL, // 60 '<'
    0x00007E007E000000ULL, // 61 '='
    0x30180C060C183000ULL, // 62 '>'
    0x3C66061C18001800ULL, // 63 '?'
    0x3C666E6E60623C00ULL, // 64 '@'
    0x183C66667E666600ULL, // 65 'A'
    0x7C66667C66667C00ULL, // 66 'B'
    0x3C66606060663C00ULL, // 67 'C'
    0x786C6666666C7800ULL, // 68 'D'
    0x7E60607C60607E00ULL, // 69 'E'
    0x7E60607C60606000ULL, // 70 'F'
    0x3C66606E66663E00ULL, // 71 'G'
    0x6666667E66666600ULL, // 72 'H'
    0x3C18181818183C00ULL, // 73 'I'
    0x1E0C0C0C6C6C3800ULL, // 74 'J'
    0x666C7870786C6600ULL, // 75 'K'
    0x6060606060627E00ULL, // 76 'L'
    0xC6EEFEFED6C6C600ULL, // 77 'M'
    0x66767E7E6E666600ULL, // 78 'N'
    0x3C66666666663C00ULL, // 79 'O'
    0x7C66667C60606000ULL, // 80 'P'
    0x3C6666666E3C0E00ULL, // 81 'Q'
    0x7C66667C6C666600ULL, // 82 'R'
    0x3C66603C06663C00ULL, // 83 'S'
    0x7E18181818181800ULL, // 84 'T'
    0x6666666666663C00ULL, // 85 'U'
    0x66666666663C1800ULL, // 86 'V'
    0xC6C6C6D6FE6C4400ULL, // 87 'W'
    0x66663C183C666600ULL, // 88 'X'
    0x6666663C18181800ULL, // 89 'Y'
    0x7E060C1830607E00ULL, // 90 'Z'
    0x3C30303030303C00ULL, // 91 '['
    0xC06030180C060200ULL, // 92 '\'
    0x3C0C0C0C0C0C3C00ULL, // 93 ']'
    0x10386CC600000000ULL, // 94 '^'
    0x00000000000000FFULL, // 95 '_'
    0x30180C0000000000ULL, // 96 '`'
    0x00003C063E663E00ULL, // 97 'a'
    0x60607C6666667C00ULL, // 98 'b'
    0x00003C6660663C00ULL, // 99 'c'
    0x06063E6666663E00ULL, // 100 'd'
    0x00003C667E603C00ULL, // 101 'e'
    0x1C36307830303000ULL, // 102 'f'
    0x00003E66663E067CULL, // 103 'g'
    0x60607C6666666600ULL, // 104 'h'
    0x1800381818183C00ULL, // 105 'i'
    0x06000E060666663CULL, // 106 'j'
    0x6060666C786C6600ULL, // 107 'k'
    0x3818181818183C00ULL, // 108 'l'
    0x0000ECFED6C6C600ULL, // 109 'm'
    0x00007C6666666600ULL, // 110 'n'
    0x00003C6666663C00ULL, // 111 'o'
    0x00007C66667C6060ULL, // 112 'p'
    0x00003E66663E0606ULL, // 113 'q'
    0x00007C6660606000ULL, // 114 'r'
    0x00003E603C067C00ULL, // 115 's'
    0x18307C3030361C00ULL, // 116 't'
    0x0000666666663E00ULL, // 117 'u'
    0x00006666663C1800ULL, // 118 'v'
    0x0000C6C6D6FE6C00ULL, // 119 'w'
    0x0000663C183C6600ULL, // 120 'x'
    0x00006666663E067CULL, // 121 'y'
    0x00007E0C18307E00ULL, // 122 'z'
    0x0E18187018180E00ULL, // 123 '{'
    0x1818180018181800ULL, // 124 '|'
    0x7018180E18187000ULL, // 125 '}'
    0x76DC000000000000ULL  // 126 '~'
};
static_assert(sizeof(kFont8x8) / sizeof(kFont8x8[0]) == 95, "ASCII font table must contain 95 glyphs");

const char* kShader3DSource = R"(
cbuffer PerObjectCB : register(b0)
{
    row_major float4x4 World;
    row_major float4x4 ViewProj;
    float4 TintColor;
    float4 PointLightPosAndRadius;
    float4 PointLightColorAndIntensity;
    float3 CameraPos;
    float TimeSeconds;
    float4 MaterialParams;
};

struct VSInput
{
    float3 pos    : POSITION;
    float3 normal : NORMAL;
    float4 color  : COLOR0;
};

struct PSInput
{
    float4 pos       : SV_POSITION;
    float3 worldPos  : TEXCOORD0;
    float3 normal    : TEXCOORD1;
    float4 color     : COLOR0;
    float  waveCrest : TEXCOORD2;
};

PSInput VSMain(VSInput input)
{
    PSInput o;
    float4 wp = mul(float4(input.pos, 1.0f), World);
    float3 wn = normalize(mul(float4(input.normal, 0.0f), World).xyz);
    float crest = 0.0f;

    if (MaterialParams.x > 0.5f)
    {
        float x = wp.x;
        float z = wp.z;
        float t = TimeSeconds;

        float h1 = sin(x * 0.78f + t * 1.85f) * cos(z * 0.68f + t * 1.35f) * 0.085f;
        float h2 = sin((x * 1.35f - z * 1.12f) + t * 2.55f) * 0.045f;
        float h3 = cos((x * 0.42f + z * 1.58f) - t * 1.15f) * 0.032f;
        float h = h1 + h2 + h3;

        float dhdx = 0.78f * cos(x * 0.78f + t * 1.85f) * cos(z * 0.68f + t * 1.35f) * 0.085f
                   + 1.35f * cos((x * 1.35f - z * 1.12f) + t * 2.55f) * 0.045f
                   - 0.42f * sin((x * 0.42f + z * 1.58f) - t * 1.15f) * 0.032f;

        float dhdz = -0.68f * sin(x * 0.78f + t * 1.85f) * sin(z * 0.68f + t * 1.35f) * 0.085f
                   - 1.12f * cos((x * 1.35f - z * 1.12f) + t * 2.55f) * 0.045f
                   - 1.58f * sin((x * 0.42f + z * 1.58f) - t * 1.15f) * 0.032f;

        wp.y += h;
        wn = normalize(float3(-dhdx * 2.1f, 1.0f, -dhdz * 2.1f));
        crest = saturate((h + 0.06f) * 4.8f);
    }

    o.worldPos = wp.xyz;
    o.normal = wn;
    o.color = input.color * TintColor;
    o.waveCrest = crest;
    o.pos = mul(wp, ViewProj);
    return o;
}

float4 PSMain(PSInput input, bool isFrontFace : SV_IsFrontFace) : SV_Target
{
    float3 N = normalize(input.normal);
    if (!isFrontFace && MaterialParams.x < 0.5f)
    {
        N = -N;
    }

    float3 V = normalize(CameraPos - input.worldPos);
    float3 sunDir = normalize(float3(-0.42f, 0.80f, -0.43f));
    float3 sunColor = float3(1.05f, 0.99f, 0.90f);

    float3 baseAlbedo = input.color.rgb;
    if (MaterialParams.x > 0.5f)
    {
        float3 deepWater = float3(0.025f, 0.115f, 0.225f);
        float3 shallowTeal = float3(0.085f, 0.305f, 0.435f);
        float3 foamTint = float3(0.45f, 0.68f, 0.78f);
        baseAlbedo = lerp(deepWater, shallowTeal, saturate(input.waveCrest));
        baseAlbedo = lerp(baseAlbedo, foamTint, pow(abs(saturate(input.waveCrest)), 3.2f) * 0.45f);
    }

    float hemiFactor = N.y * 0.5f + 0.5f;
    float3 skyAmb = float3(0.30f, 0.40f, 0.54f);
    float3 seaAmb = float3(0.06f, 0.14f, 0.22f);
    float3 ambient = lerp(seaAmb, skyAmb, hemiFactor);

    float ndotl = saturate(dot(N, sunDir));
    float3 H = normalize(sunDir + V);
    float specPow = max(4.0f, MaterialParams.z);
    float specStr = MaterialParams.w;
    float sunSpec = pow(saturate(dot(N, H)), specPow) * specStr;

    float3 lit = baseAlbedo * (ambient + sunColor * ndotl * 0.88f) + sunColor * sunSpec;

    if (PointLightPosAndRadius.w > 0.05f && PointLightColorAndIntensity.w > 0.001f)
    {
        float3 toLight = PointLightPosAndRadius.xyz - input.worldPos;
        float dist = length(toLight);
        float radius = PointLightPosAndRadius.w;
        if (dist < radius)
        {
            float3 pDir = toLight / max(dist, 0.001f);
            float atten = saturate(1.0f - dist / radius);
            atten = atten * atten;
            float pDiff = saturate(dot(N, pDir)) * 0.75f + 0.25f;
            float3 pH = normalize(pDir + V);
            float pSpec = pow(saturate(dot(N, pH)), 24.0f) * 0.55f;
            float3 pCol = PointLightColorAndIntensity.rgb * PointLightColorAndIntensity.w;
            lit += (baseAlbedo * pDiff + pSpec) * pCol * atten;
        }
    }

    lit += baseAlbedo * MaterialParams.y;

    float camDist = length(CameraPos - input.worldPos);
    float fogFactor = saturate((camDist - 32.0f) / 48.0f);
    float3 horizonFog = float3(0.045f, 0.095f, 0.175f);
    lit = lerp(lit, horizonFog, fogFactor * 0.82f);

    return float4(lit, input.color.a);
}
)";

const char* kShader2DSource = R"(
cbuffer UIViewportCB : register(b0)
{
    float2 ViewportSize;
    float2 Padding;
};

Texture2D FontAtlas : register(t0);
SamplerState PointSamp : register(s0);

struct VSInput
{
    float2 pos   : POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

struct PSInput
{
    float4 pos   : SV_POSITION;
    float2 uv    : TEXCOORD0;
    float4 color : COLOR0;
};

PSInput VSMain2D(VSInput input)
{
    PSInput o;
    float nx = (input.pos.x / max(1.0f, ViewportSize.x)) * 2.0f - 1.0f;
    float ny = 1.0f - (input.pos.y / max(1.0f, ViewportSize.y)) * 2.0f;
    o.pos = float4(nx, ny, 0.0f, 1.0f);
    o.uv = input.uv;
    o.color = input.color;
    return o;
}

float4 PSMain2D(PSInput input) : SV_Target
{
    float4 texel = FontAtlas.Sample(PointSamp, input.uv);
    float4 outCol = texel * input.color;
    if (outCol.a < 0.01f)
    {
        discard;
    }
    return outCol;
}
)";

} // namespace

Mat4 Mat4::Identity()
{
    Mat4 r{};
    r.m[0][0] = 1.0f;
    r.m[1][1] = 1.0f;
    r.m[2][2] = 1.0f;
    r.m[3][3] = 1.0f;
    return r;
}

Mat4 Mat4::Scaling(float sx, float sy, float sz)
{
    Mat4 r{};
    r.m[0][0] = sx;
    r.m[1][1] = sy;
    r.m[2][2] = sz;
    r.m[3][3] = 1.0f;
    return r;
}

Mat4 Mat4::RotationX(float rad)
{
    Mat4 r = Identity();
    float c = std::cos(rad);
    float s = std::sin(rad);
    r.m[1][1] = c;
    r.m[1][2] = s;
    r.m[2][1] = -s;
    r.m[2][2] = c;
    return r;
}

Mat4 Mat4::RotationY(float rad)
{
    Mat4 r = Identity();
    float c = std::cos(rad);
    float s = std::sin(rad);
    r.m[0][0] = c;
    r.m[0][2] = -s;
    r.m[2][0] = s;
    r.m[2][2] = c;
    return r;
}

Mat4 Mat4::RotationZ(float rad)
{
    Mat4 r = Identity();
    float c = std::cos(rad);
    float s = std::sin(rad);
    r.m[0][0] = c;
    r.m[0][1] = s;
    r.m[1][0] = -s;
    r.m[1][1] = c;
    return r;
}

Mat4 Mat4::Translation(float tx, float ty, float tz)
{
    Mat4 r = Identity();
    r.m[3][0] = tx;
    r.m[3][1] = ty;
    r.m[3][2] = tz;
    return r;
}

Mat4 Mat4::LookAtLH(Vec3 eye, Vec3 target, Vec3 up)
{
    Vec3 zaxis = Normalize3(Sub3(target, eye));
    Vec3 xaxis = Normalize3(Cross3(up, zaxis));
    Vec3 yaxis = Cross3(zaxis, xaxis);

    Mat4 r = Identity();
    r.m[0][0] = xaxis.x; r.m[0][1] = yaxis.x; r.m[0][2] = zaxis.x; r.m[0][3] = 0.0f;
    r.m[1][0] = xaxis.y; r.m[1][1] = yaxis.y; r.m[1][2] = zaxis.y; r.m[1][3] = 0.0f;
    r.m[2][0] = xaxis.z; r.m[2][1] = yaxis.z; r.m[2][2] = zaxis.z; r.m[2][3] = 0.0f;
    r.m[3][0] = -Dot3(xaxis, eye);
    r.m[3][1] = -Dot3(yaxis, eye);
    r.m[3][2] = -Dot3(zaxis, eye);
    r.m[3][3] = 1.0f;
    return r;
}

Mat4 Mat4::PerspectiveFovLH(float fovYRad, float aspect, float nearZ, float farZ)
{
    float yScale = 1.0f / std::tan(fovYRad * 0.5f);
    float xScale = yScale / std::max(0.1f, aspect);
    float q = farZ / (farZ - nearZ);

    Mat4 r{};
    r.m[0][0] = xScale;
    r.m[1][1] = yScale;
    r.m[2][2] = q;
    r.m[2][3] = 1.0f;
    r.m[3][2] = -nearZ * q;
    return r;
}

Mat4 Mat4::Multiply(const Mat4& a, const Mat4& b)
{
    Mat4 r{};
    for (int i = 0; i < 4; ++i)
    {
        for (int j = 0; j < 4; ++j)
        {
            r.m[i][j] = a.m[i][0] * b.m[0][j]
                      + a.m[i][1] * b.m[1][j]
                      + a.m[i][2] * b.m[2][j]
                      + a.m[i][3] * b.m[3][j];
        }
    }
    return r;
}

bool Mat4::Invert(const Mat4& in, Mat4& out)
{
    double a[16];
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            a[r * 4 + c] = static_cast<double>(in.m[r][c]);
        }
    }

    double inv[16];
    inv[0] = a[5]  * a[10] * a[15] - a[5]  * a[11] * a[14] - a[9]  * a[6]  * a[15] +
             a[9]  * a[7]  * a[14] + a[13] * a[6]  * a[11] - a[13] * a[7]  * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4]  * a[11] * a[14] + a[8]  * a[6]  * a[15] -
             a[8]  * a[7]  * a[14] - a[12] * a[6]  * a[11] + a[12] * a[7]  * a[10];
    inv[8] = a[4]  * a[9]  * a[15] - a[4]  * a[11] * a[13] - a[8]  * a[5]  * a[15] +
             a[8]  * a[7]  * a[13] + a[12] * a[5]  * a[11] - a[12] * a[7]  * a[9];
    inv[12] = -a[4]* a[9]  * a[14] + a[4]  * a[10] * a[13] + a[8]  * a[5]  * a[14] -
              a[8] * a[6]  * a[13] - a[12] * a[5]  * a[10] + a[12] * a[6]  * a[9];

    inv[1] = -a[1] * a[10] * a[15] + a[1]  * a[11] * a[14] + a[9]  * a[2]  * a[15] -
             a[9]  * a[3]  * a[14] - a[13] * a[2]  * a[11] + a[13] * a[3]  * a[10];
    inv[5] = a[0]  * a[10] * a[15] - a[0]  * a[11] * a[14] - a[8]  * a[2]  * a[15] +
             a[8]  * a[3]  * a[14] + a[12] * a[2]  * a[11] - a[12] * a[3]  * a[10];
    inv[9] = -a[0] * a[9]  * a[15] + a[0]  * a[11] * a[13] + a[8]  * a[1]  * a[15] -
             a[8]  * a[3]  * a[13] - a[12] * a[1]  * a[11] + a[12] * a[3]  * a[9];
    inv[13] = a[0] * a[9]  * a[14] - a[0]  * a[10] * a[13] - a[8]  * a[1]  * a[14] +
              a[8] * a[2]  * a[13] + a[12] * a[1]  * a[10] - a[12] * a[2]  * a[9];

    inv[2] = a[1]  * a[6]  * a[15] - a[1]  * a[7]  * a[14] - a[5]  * a[2]  * a[15] +
             a[5]  * a[3]  * a[14] + a[13] * a[2]  * a[7]  - a[13] * a[3]  * a[6];
    inv[6] = -a[0] * a[6]  * a[15] + a[0]  * a[7]  * a[14] + a[4]  * a[2]  * a[15] -
             a[4]  * a[3]  * a[14] - a[12] * a[2]  * a[7]  + a[12] * a[3]  * a[6];
    inv[10] = a[0] * a[5]  * a[15] - a[0]  * a[7]  * a[13] - a[4]  * a[1]  * a[15] +
              a[4] * a[3]  * a[13] + a[12] * a[1]  * a[7]  - a[12] * a[3]  * a[5];
    inv[14] = -a[0]* a[5]  * a[14] + a[0]  * a[6]  * a[13] + a[4]  * a[1]  * a[14] -
              a[4] * a[2]  * a[13] - a[12] * a[1]  * a[6]  + a[12] * a[2]  * a[5];

    inv[3] = -a[1] * a[6]  * a[11] + a[1]  * a[7]  * a[10] + a[5]  * a[2]  * a[11] -
             a[5]  * a[3]  * a[10] - a[9]  * a[2]  * a[7]  + a[9]  * a[3]  * a[6];
    inv[7] = a[0]  * a[6]  * a[11] - a[0]  * a[7]  * a[10] - a[4]  * a[2]  * a[11] +
             a[4]  * a[3]  * a[10] + a[8]  * a[2]  * a[7]  - a[8]  * a[3]  * a[6];
    inv[11] = -a[0]* a[5]  * a[11] + a[0]  * a[7]  * a[9]  + a[4]  * a[1]  * a[11] -
              a[4] * a[3]  * a[9]  - a[8]  * a[1]  * a[7]  + a[8]  * a[3]  * a[5];
    inv[15] = a[0] * a[5]  * a[10] - a[0]  * a[6]  * a[9]  - a[4]  * a[1]  * a[10] +
              a[4] * a[2]  * a[9]  + a[8]  * a[1]  * a[6]  - a[8]  * a[2]  * a[5];

    double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (std::abs(det) < 1e-12)
    {
        return false;
    }

    double invDet = 1.0 / det;
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            out.m[r][c] = static_cast<float>(inv[r * 4 + c] * invDet);
        }
    }
    return true;
}

D3D11Renderer::D3D11Renderer() = default;

D3D11Renderer::~D3D11Renderer()
{
    Shutdown();
}

bool D3D11Renderer::Initialize(HWND hwnd, int width, int height)
{
    if (initialized_)
    {
        return true;
    }

    width_ = std::max(64, width);
    height_ = std::max(64, height);

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = static_cast<UINT>(width_);
    sd.BufferDesc.Height = static_cast<UINT>(height_);
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL createdLevel = D3D_FEATURE_LEVEL_11_0;

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        featureLevels,
        static_cast<UINT>(sizeof(featureLevels) / sizeof(featureLevels[0])),
        D3D11_SDK_VERSION,
        &sd,
        swapChain_.GetAddressOf(),
        device_.GetAddressOf(),
        &createdLevel,
        context_.GetAddressOf());

    if (FAILED(hr))
    {
        usingWarp_ = true;
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            0,
            featureLevels,
            static_cast<UINT>(sizeof(featureLevels) / sizeof(featureLevels[0])),
            D3D11_SDK_VERSION,
            &sd,
            swapChain_.GetAddressOf(),
            device_.GetAddressOf(),
            &createdLevel,
            context_.GetAddressOf());
    }

    if (FAILED(hr) || !device_ || !context_ || !swapChain_)
    {
        return false;
    }

    if (!CreateRenderTargetAndDepth(width_, height_))
    {
        return false;
    }

    if (!CompileShadersAndStates())
    {
        return false;
    }

    if (!CreateFontAtlasTexture())
    {
        return false;
    }

    meshLoader_.LoadAllMeshes();
    if (!BuildSceneMeshes())
    {
        return false;
    }

    batch2D_.reserve(MAX_2D_VERTICES);
    UpdateCameraMatrices();

    initialized_ = true;
    return true;
}

void D3D11Renderer::Shutdown()
{
    if (context_)
    {
        context_->ClearState();
    }

    for (auto& m : assetGpuMeshes_)
    {
        m.vb.Reset();
        m.ib.Reset();
        m.indexCount = 0;
    }
    oceanMesh_ = {};
    unitBoxMesh_ = {};
    unitCylinderMesh_ = {};
    flatRingMesh_ = {};

    pointSampler_.Reset();
    fontSrv_.Reset();
    fontTex_.Reset();
    vb2D_.Reset();
    cb2D_.Reset();
    layout2D_.Reset();
    ps2D_.Reset();
    vs2D_.Reset();

    cb3D_.Reset();
    layout3D_.Reset();
    ps3D_.Reset();
    vs3D_.Reset();

    rasterCullNone_.Reset();
    rasterCullBack_.Reset();
    blendAlpha_.Reset();
    blendOpaque_.Reset();
    depthDisabled_.Reset();
    depthReadOnly_.Reset();
    depthReadWrite_.Reset();

    dsv_.Reset();
    depthTex_.Reset();
    rtv_.Reset();
    swapChain_.Reset();
    context_.Reset();
    device_.Reset();

    initialized_ = false;
}

bool D3D11Renderer::CreateRenderTargetAndDepth(int width, int height)
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
    HRESULT hr = swapChain_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(backBuffer.GetAddressOf()));
    if (FAILED(hr))
    {
        return false;
    }

    hr = device_->CreateRenderTargetView(backBuffer.Get(), nullptr, rtv_.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    D3D11_TEXTURE2D_DESC dd{};
    dd.Width = static_cast<UINT>(width);
    dd.Height = static_cast<UINT>(height);
    dd.MipLevels = 1;
    dd.ArraySize = 1;
    dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
    dd.SampleDesc.Count = 1;
    dd.SampleDesc.Quality = 0;
    dd.Usage = D3D11_USAGE_DEFAULT;
    dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;

    hr = device_->CreateTexture2D(&dd, nullptr, depthTex_.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    hr = device_->CreateDepthStencilView(depthTex_.Get(), nullptr, dsv_.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    D3D11_VIEWPORT vp{};
    vp.TopLeftX = 0.0f;
    vp.TopLeftY = 0.0f;
    vp.Width = static_cast<float>(width);
    vp.Height = static_cast<float>(height);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);

    return true;
}

void D3D11Renderer::Resize(int width, int height)
{
    if (!initialized_ || width <= 0 || height <= 0)
    {
        return;
    }
    if (width == width_ && height == height_)
    {
        return;
    }

    width_ = width;
    height_ = height;

    context_->OMSetRenderTargets(0, nullptr, nullptr);
    rtv_.Reset();
    dsv_.Reset();
    depthTex_.Reset();

    if (SUCCEEDED(swapChain_->ResizeBuffers(0, static_cast<UINT>(width_), static_cast<UINT>(height_), DXGI_FORMAT_UNKNOWN, 0)))
    {
        CreateRenderTargetAndDepth(width_, height_);
        UpdateCameraMatrices();
    }
}

bool D3D11Renderer::CompileShadersAndStates()
{
    Microsoft::WRL::ComPtr<ID3DBlob> vsBlob;
    Microsoft::WRL::ComPtr<ID3DBlob> psBlob;
    Microsoft::WRL::ComPtr<ID3DBlob> errBlob;

    HRESULT hr = D3DCompile(
        kShader3DSource,
        std::strlen(kShader3DSource),
        "Shader3D",
        nullptr,
        nullptr,
        "VSMain",
        "vs_4_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        vsBlob.GetAddressOf(),
        errBlob.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    errBlob.Reset();
    hr = D3DCompile(
        kShader3DSource,
        std::strlen(kShader3DSource),
        "Shader3D",
        nullptr,
        nullptr,
        "PSMain",
        "ps_4_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        psBlob.GetAddressOf(),
        errBlob.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vs3D_.GetAddressOf())))
    {
        return false;
    }
    if (FAILED(device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, ps3D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_INPUT_ELEMENT_DESC layout3DDesc[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    if (FAILED(device_->CreateInputLayout(layout3DDesc, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), layout3D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = sizeof(PerObjectCBData);
    cbDesc.Usage = D3D11_USAGE_DEFAULT;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device_->CreateBuffer(&cbDesc, nullptr, cb3D_.GetAddressOf())))
    {
        return false;
    }

    vsBlob.Reset();
    psBlob.Reset();
    errBlob.Reset();

    hr = D3DCompile(
        kShader2DSource,
        std::strlen(kShader2DSource),
        "Shader2D",
        nullptr,
        nullptr,
        "VSMain2D",
        "vs_4_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        vsBlob.GetAddressOf(),
        errBlob.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    errBlob.Reset();
    hr = D3DCompile(
        kShader2DSource,
        std::strlen(kShader2DSource),
        "Shader2D",
        nullptr,
        nullptr,
        "PSMain2D",
        "ps_4_0",
        D3DCOMPILE_OPTIMIZATION_LEVEL3,
        0,
        psBlob.GetAddressOf(),
        errBlob.GetAddressOf());
    if (FAILED(hr))
    {
        return false;
    }

    if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vs2D_.GetAddressOf())))
    {
        return false;
    }
    if (FAILED(device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, ps2D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_INPUT_ELEMENT_DESC layout2DDesc[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 0,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 8,  D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0}
    };
    if (FAILED(device_->CreateInputLayout(layout2DDesc, 3, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), layout2D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_BUFFER_DESC cb2DDesc{};
    cb2DDesc.ByteWidth = sizeof(UIViewportCBData);
    cb2DDesc.Usage = D3D11_USAGE_DEFAULT;
    cb2DDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    if (FAILED(device_->CreateBuffer(&cb2DDesc, nullptr, cb2D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_BUFFER_DESC vb2DDesc{};
    vb2DDesc.ByteWidth = static_cast<UINT>(MAX_2D_VERTICES * sizeof(Vertex2D));
    vb2DDesc.Usage = D3D11_USAGE_DYNAMIC;
    vb2DDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vb2DDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&vb2DDesc, nullptr, vb2D_.GetAddressOf())))
    {
        return false;
    }

    D3D11_DEPTH_STENCIL_DESC dsDesc{};
    dsDesc.DepthEnable = TRUE;
    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    dsDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(device_->CreateDepthStencilState(&dsDesc, depthReadWrite_.GetAddressOf())))
    {
        return false;
    }

    dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (FAILED(device_->CreateDepthStencilState(&dsDesc, depthReadOnly_.GetAddressOf())))
    {
        return false;
    }

    dsDesc.DepthEnable = FALSE;
    if (FAILED(device_->CreateDepthStencilState(&dsDesc, depthDisabled_.GetAddressOf())))
    {
        return false;
    }

    D3D11_BLEND_DESC bDesc{};
    bDesc.RenderTarget[0].BlendEnable = FALSE;
    bDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(device_->CreateBlendState(&bDesc, blendOpaque_.GetAddressOf())))
    {
        return false;
    }

    bDesc.RenderTarget[0].BlendEnable = TRUE;
    bDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (FAILED(device_->CreateBlendState(&bDesc, blendAlpha_.GetAddressOf())))
    {
        return false;
    }

    D3D11_RASTERIZER_DESC rDesc{};
    rDesc.FillMode = D3D11_FILL_SOLID;
    rDesc.CullMode = D3D11_CULL_BACK;
    rDesc.DepthClipEnable = TRUE;
    if (FAILED(device_->CreateRasterizerState(&rDesc, rasterCullBack_.GetAddressOf())))
    {
        return false;
    }

    rDesc.CullMode = D3D11_CULL_NONE;
    if (FAILED(device_->CreateRasterizerState(&rDesc, rasterCullNone_.GetAddressOf())))
    {
        return false;
    }

    return true;
}

bool D3D11Renderer::CreateFontAtlasTexture()
{
    constexpr int ATLAS_W = 128;
    constexpr int ATLAS_H = 48;
    std::vector<uint32_t> pixels(ATLAS_W * ATLAS_H, 0x00FFFFFFu);

    for (int idx = 0; idx < 95; ++idx)
    {
        int cellCol = idx % 16;
        int cellRow = idx / 16;
        uint64_t glyph = kFont8x8[idx];

        for (int py = 0; py < 8; ++py)
        {
            uint8_t rowBits = static_cast<uint8_t>((glyph >> ((7 - py) * 8)) & 0xFFu);
            for (int px = 0; px < 8; ++px)
            {
                bool lit = (rowBits & (0x80u >> px)) != 0;
                int tx = cellCol * 8 + px;
                int ty = cellRow * 8 + py;
                pixels[ty * ATLAS_W + tx] = lit ? 0xFFFFFFFFu : 0x00FFFFFFu;
            }
        }
    }

    for (int py = 0; py < 8; ++py)
    {
        for (int px = 0; px < 8; ++px)
        {
            int tx = 15 * 8 + px;
            int ty = 5 * 8 + py;
            pixels[ty * ATLAS_W + tx] = 0xFFFFFFFFu;
        }
    }

    D3D11_TEXTURE2D_DESC td{};
    td.Width = ATLAS_W;
    td.Height = ATLAS_H;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData{};
    initData.pSysMem = pixels.data();
    initData.SysMemPitch = ATLAS_W * sizeof(uint32_t);

    if (FAILED(device_->CreateTexture2D(&td, &initData, fontTex_.GetAddressOf())))
    {
        return false;
    }

    if (FAILED(device_->CreateShaderResourceView(fontTex_.Get(), nullptr, fontSrv_.GetAddressOf())))
    {
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD = D3D11_FLOAT32_MAX;

    if (FAILED(device_->CreateSamplerState(&sampDesc, pointSampler_.GetAddressOf())))
    {
        return false;
    }

    return true;
}

bool D3D11Renderer::UploadMesh(const MeshData& cpuMesh, GpuMesh& outGpu)
{
    if (cpuMesh.vertices.empty() || cpuMesh.indices.empty())
    {
        return false;
    }

    D3D11_BUFFER_DESC vbd{};
    vbd.ByteWidth = static_cast<UINT>(cpuMesh.vertices.size() * sizeof(Vertex3D));
    vbd.Usage = D3D11_USAGE_IMMUTABLE;
    vbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;

    D3D11_SUBRESOURCE_DATA vInit{};
    vInit.pSysMem = cpuMesh.vertices.data();
    if (FAILED(device_->CreateBuffer(&vbd, &vInit, outGpu.vb.ReleaseAndGetAddressOf())))
    {
        return false;
    }

    D3D11_BUFFER_DESC ibd{};
    ibd.ByteWidth = static_cast<UINT>(cpuMesh.indices.size() * sizeof(uint32_t));
    ibd.Usage = D3D11_USAGE_IMMUTABLE;
    ibd.BindFlags = D3D11_BIND_INDEX_BUFFER;

    D3D11_SUBRESOURCE_DATA iInit{};
    iInit.pSysMem = cpuMesh.indices.data();
    if (FAILED(device_->CreateBuffer(&ibd, &iInit, outGpu.ib.ReleaseAndGetAddressOf())))
    {
        return false;
    }

    outGpu.indexCount = static_cast<UINT>(cpuMesh.indices.size());
    return true;
}

bool D3D11Renderer::BuildSceneMeshes()
{
    for (size_t i = 0; i < static_cast<size_t>(EMeshAsset::Count); ++i)
    {
        if (!UploadMesh(meshLoader_.GetMesh(static_cast<EMeshAsset>(i)), assetGpuMeshes_[i]))
        {
            return false;
        }
    }

    MeshData oceanCpu;
    constexpr int GRID_N = 96;
    constexpr float OCEAN_EXTENT = 72.0f;
    oceanCpu.vertices.reserve((GRID_N + 1) * (GRID_N + 1));
    for (int gz = 0; gz <= GRID_N; ++gz)
    {
        float fz = (static_cast<float>(gz) / static_cast<float>(GRID_N) - 0.5f) * 2.0f * OCEAN_EXTENT;
        for (int gx = 0; gx <= GRID_N; ++gx)
        {
            float fx = (static_cast<float>(gx) / static_cast<float>(GRID_N) - 0.5f) * 2.0f * OCEAN_EXTENT;
            oceanCpu.vertices.push_back({{fx, -0.04f, fz}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 1.0f, 1.0f}});
        }
    }
    for (int gz = 0; gz < GRID_N; ++gz)
    {
        for (int gx = 0; gx < GRID_N; ++gx)
        {
            uint32_t i0 = static_cast<uint32_t>(gz * (GRID_N + 1) + gx);
            uint32_t i1 = i0 + 1;
            uint32_t i2 = static_cast<uint32_t>((gz + 1) * (GRID_N + 1) + gx);
            uint32_t i3 = i2 + 1;
            oceanCpu.indices.push_back(i0);
            oceanCpu.indices.push_back(i2);
            oceanCpu.indices.push_back(i1);
            oceanCpu.indices.push_back(i1);
            oceanCpu.indices.push_back(i2);
            oceanCpu.indices.push_back(i3);
        }
    }
    if (!UploadMesh(oceanCpu, oceanMesh_))
    {
        return false;
    }

    MeshData boxCpu;
    MeshLoader::AppendBox(boxCpu, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f);
    if (!UploadMesh(boxCpu, unitBoxMesh_))
    {
        return false;
    }

    MeshData cylCpu;
    MeshLoader::AppendCylinder(cylCpu, 0.0f, 0.0f, 0.0f, 0.42f, 0.22f, 1.0f, 14, 1.0f, 1.0f, 1.0f, 1.0f);
    if (!UploadMesh(cylCpu, unitCylinderMesh_))
    {
        return false;
    }

    MeshData ringCpu = MeshLoader::CreateFlatRingMesh(0.76f, 1.0f, 28);
    if (!UploadMesh(ringCpu, flatRingMesh_))
    {
        return false;
    }

    return true;
}

void D3D11Renderer::SetCameraOrbit(float yawRadians, float pitchRadians, float distance)
{
    camYaw_ = yawRadians;
    camPitch_ = std::max(0.28f, std::min(1.42f, pitchRadians));
    camDistance_ = std::max(8.0f, std::min(52.0f, distance));
    UpdateCameraMatrices();
}

void D3D11Renderer::AdjustCameraOrbit(float deltaYaw, float deltaPitch, float deltaZoom)
{
    SetCameraOrbit(camYaw_ + deltaYaw, camPitch_ + deltaPitch, camDistance_ + deltaZoom);
}

void D3D11Renderer::ResetCameraForMode(EGameRuleMode mode, EMatchPhase phase, int sharedArenaSize)
{
    camYaw_ = 0.0f;
    if (phase == EMatchPhase::Lobby)
    {
        camPitch_ = 0.58f;
        camDistance_ = 16.5f;
        camTarget_ = {0.0f, 0.0f, 0.0f};
    }
    else if (phase == EMatchPhase::Placement)
    {
        if (mode == EGameRuleMode::SharedOceanArena)
        {
            camPitch_ = 0.96f;
            camDistance_ = static_cast<float>(sharedArenaSize) * 1.25f + 5.5f;
        }
        else
        {
            camPitch_ = 0.90f;
            camDistance_ = 15.8f;
        }
        camTarget_ = {0.0f, 0.0f, -0.4f};
    }
    else
    {
        if (mode == EGameRuleMode::SharedOceanArena)
        {
            camPitch_ = 0.95f;
            camDistance_ = static_cast<float>(sharedArenaSize) * 1.22f + 6.0f;
            camTarget_ = {0.0f, 0.0f, -0.5f};
        }
        else
        {
            camPitch_ = 0.86f;
            camDistance_ = 22.8f;
            camTarget_ = {0.0f, 0.0f, -0.6f};
        }
    }
    UpdateCameraMatrices();
}

void D3D11Renderer::UpdateCameraMatrices()
{
    float cosP = std::cos(camPitch_);
    float sinP = std::sin(camPitch_);
    float sinY = std::sin(camYaw_);
    float cosY = std::cos(camYaw_);

    Vec3 shakeOffset{0.0f, 0.0f, 0.0f};
    if (shakeTimer_ > 0.0f && shakeMagnitude_ > 0.001f)
    {
        shakeOffset.x = std::sin(timeSeconds_ * 67.0f) * shakeMagnitude_;
        shakeOffset.y = std::cos(timeSeconds_ * 83.0f) * shakeMagnitude_ * 0.7f;
        shakeOffset.z = std::sin(timeSeconds_ * 53.0f) * shakeMagnitude_;
    }

    Vec3 target = Add3(camTarget_, shakeOffset);
    camEye_ = {
        target.x + sinY * cosP * camDistance_,
        target.y + sinP * camDistance_,
        target.z - cosY * cosP * camDistance_
    };

    float aspect = static_cast<float>(std::max(1, width_)) / static_cast<float>(std::max(1, height_));
    Mat4 view = Mat4::LookAtLH(camEye_, target, {0.0f, 1.0f, 0.0f});
    Mat4 proj = Mat4::PerspectiveFovLH(PI_F * 0.27f, aspect, 0.25f, 140.0f);
    viewProj_ = Mat4::Multiply(view, proj);
    Mat4::Invert(viewProj_, invViewProj_);
}

Vec3 D3D11Renderer::GridCellToWorld(Vec3 boardCenter, int gridWidth, int gridHeight, GridCoord cell, float y)
{
    float wx = boardCenter.x - static_cast<float>(gridWidth) * 0.5f + (static_cast<float>(cell.x) + 0.5f);
    float wz = boardCenter.z + static_cast<float>(gridHeight) * 0.5f - (static_cast<float>(cell.y) + 0.5f);
    return {wx, y, wz};
}

Vec3 D3D11Renderer::ShipCenterToWorld(Vec3 boardCenter, int gridWidth, int gridHeight, const ShipInstance& ship, float y)
{
    int len = std::max(1, static_cast<int>(ship.length));
    Vec3 first = GridCellToWorld(boardCenter, gridWidth, gridHeight, ship.GetSegmentCoord(0), y);
    Vec3 last = GridCellToWorld(boardCenter, gridWidth, gridHeight, ship.GetSegmentCoord(len - 1), y);
    return {(first.x + last.x) * 0.5f, y, (first.z + last.z) * 0.5f};
}

Color4 D3D11Renderer::GetPlayerSlotAccentColor(uint8_t slot, float alpha)
{
    switch (slot % MAX_PLAYERS)
    {
    case 0:  return Color4(0.32f, 0.68f, 0.96f, alpha);
    case 1:  return Color4(0.95f, 0.36f, 0.32f, alpha);
    case 2:  return Color4(0.30f, 0.88f, 0.54f, alpha);
    case 3:  return Color4(0.96f, 0.78f, 0.24f, alpha);
    case 4:  return Color4(0.76f, 0.44f, 0.96f, alpha);
    case 5:  return Color4(0.98f, 0.55f, 0.20f, alpha);
    case 6:  return Color4(0.24f, 0.88f, 0.88f, alpha);
    default: return Color4(0.94f, 0.44f, 0.74f, alpha);
    }
}

bool D3D11Renderer::ScreenToGridCell(
    int mouseX,
    int mouseY,
    Vec3 boardCenter,
    int gridWidth,
    int gridHeight,
    GridCoord& outCell) const
{
    if (width_ <= 0 || height_ <= 0 || gridWidth <= 0 || gridHeight <= 0)
    {
        return false;
    }

    float ndcX = (2.0f * static_cast<float>(mouseX) / static_cast<float>(width_)) - 1.0f;
    float ndcY = 1.0f - (2.0f * static_cast<float>(mouseY) / static_cast<float>(height_));

    auto unproject = [&](float zNdc) -> Vec3
    {
        float x = ndcX * invViewProj_.m[0][0] + ndcY * invViewProj_.m[1][0] + zNdc * invViewProj_.m[2][0] + invViewProj_.m[3][0];
        float y = ndcX * invViewProj_.m[0][1] + ndcY * invViewProj_.m[1][1] + zNdc * invViewProj_.m[2][1] + invViewProj_.m[3][1];
        float z = ndcX * invViewProj_.m[0][2] + ndcY * invViewProj_.m[1][2] + zNdc * invViewProj_.m[2][2] + invViewProj_.m[3][2];
        float w = ndcX * invViewProj_.m[0][3] + ndcY * invViewProj_.m[1][3] + zNdc * invViewProj_.m[2][3] + invViewProj_.m[3][3];
        if (std::abs(w) > 1e-6f)
        {
            float invW = 1.0f / w;
            return {x * invW, y * invW, z * invW};
        }
        return {x, y, z};
    };

    Vec3 nearPt = unproject(0.0f);
    Vec3 farPt = unproject(1.0f);
    Vec3 dir = Normalize3(Sub3(farPt, nearPt));

    if (std::abs(dir.y) < 1e-5f)
    {
        return false;
    }

    float t = -nearPt.y / dir.y;
    if (t < 0.0f)
    {
        return false;
    }

    float hitX = nearPt.x + dir.x * t;
    float hitZ = nearPt.z + dir.z * t;

    float localX = hitX - (boardCenter.x - static_cast<float>(gridWidth) * 0.5f);
    float localZFromTop = (boardCenter.z + static_cast<float>(gridHeight) * 0.5f) - hitZ;

    int col = static_cast<int>(std::floor(localX));
    int row = static_cast<int>(std::floor(localZFromTop));

    if (col < 0 || col >= gridWidth || row < 0 || row >= gridHeight)
    {
        return false;
    }

    outCell = {col, row};
    return true;
}

bool D3D11Renderer::ProjectWorldToScreen(Vec3 worldPos, float& outScreenX, float& outScreenY) const
{
    float cx = worldPos.x * viewProj_.m[0][0] + worldPos.y * viewProj_.m[1][0] + worldPos.z * viewProj_.m[2][0] + viewProj_.m[3][0];
    float cy = worldPos.x * viewProj_.m[0][1] + worldPos.y * viewProj_.m[1][1] + worldPos.z * viewProj_.m[2][1] + viewProj_.m[3][1];
    float cw = worldPos.x * viewProj_.m[0][3] + worldPos.y * viewProj_.m[1][3] + worldPos.z * viewProj_.m[2][3] + viewProj_.m[3][3];
    if (cw <= 0.05f)
    {
        return false;
    }

    float ndcX = cx / cw;
    float ndcY = cy / cw;
    outScreenX = (ndcX * 0.5f + 0.5f) * static_cast<float>(width_);
    outScreenY = (0.5f - ndcY * 0.5f) * static_cast<float>(height_);
    return true;
}

void D3D11Renderer::BeginFrame(float clearR, float clearG, float clearB)
{
    if (!initialized_ || !rtv_ || !dsv_)
    {
        return;
    }

    batch2D_.clear();

    const float clearColor[4] = {clearR, clearG, clearB, 1.0f};
    context_->OMSetRenderTargets(1, rtv_.GetAddressOf(), dsv_.Get());
    context_->ClearRenderTargetView(rtv_.Get(), clearColor);
    context_->ClearDepthStencilView(dsv_.Get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);

    D3D11_VIEWPORT vp{};
    vp.Width = static_cast<float>(width_);
    vp.Height = static_cast<float>(height_);
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);
}

bool D3D11Renderer::EndFrame(bool vsync)
{
    if (!initialized_ || !swapChain_)
    {
        return false;
    }

    Flush2D();
    HRESULT hr = swapChain_->Present(vsync ? 1u : 0u, 0u);
    return SUCCEEDED(hr);
}

void D3D11Renderer::ResetMatchVisuals()
{
    activeShells_.clear();
    activeExplosions_.clear();
    activeSplashes_.clear();
    activeRipples_.clear();
    activeDebris_.clear();
    activeSmoke_.clear();
    sinkingShips_.clear();
    demoSinking_.active = false;
    activePointLightIntensity_ = 0.0f;
    shakeTimer_ = 0.0f;
    shakeMagnitude_ = 0.0f;
}

void D3D11Renderer::TriggerShotAnimation(
    const ShotRecord& record,
    Vec3 boardCenterOffset,
    int boardWidth,
    int boardHeight,
    Vec3 launchOrigin)
{
    if (record.outcome == EShotOutcome::Invalid || record.outcome == EShotOutcome::AlreadyShot)
    {
        return;
    }

    Vec3 targetWorld = GridCellToWorld(boardCenterOffset, boardWidth, boardHeight, record.coord, 0.05f);

    ShellFlightAnim shell{};
    shell.startPos = launchOrigin;
    shell.targetPos = targetWorld;
    shell.elapsed = 0.0f;
    shell.duration = 0.35f;
    shell.arcHeight = 4.2f;
    shell.nextTrailTime = 0.0f;
    shell.outcome = record.outcome;
    activeShells_.push_back(shell);
}

void D3D11Renderer::TriggerExplosionEffect(Vec3 worldPos, float scale)
{
    ExplosionAnim exp{};
    exp.pos = worldPos;
    exp.elapsed = 0.0f;
    exp.duration = 1.4f;
    exp.scale = scale;
    activeExplosions_.push_back(exp);

    RippleRingAnim shock{};
    shock.pos = {worldPos.x, 0.03f, worldPos.z};
    shock.color = Color4(1.0f, 0.68f, 0.25f, 0.92f);
    shock.startRadius = 0.18f * scale;
    shock.endRadius = 2.85f * scale;
    shock.duration = 0.95f;
    activeRipples_.push_back(shock);

    for (int i = 0; i < 18; ++i)
    {
        float angle = TWO_PI_F * static_cast<float>(i) / 18.0f + RandRange(fxRng_, -0.18f, 0.18f);
        float radialSpeed = RandRange(fxRng_, 1.8f, 5.2f) * scale;
        float upSpeed = RandRange(fxRng_, 3.6f, 7.6f) * scale;

        DebrisParticle p{};
        p.pos = {worldPos.x, worldPos.y + 0.18f, worldPos.z};
        p.vel = {std::cos(angle) * radialSpeed, upSpeed, std::sin(angle) * radialSpeed};
        p.rot = {RandRange(fxRng_, 0.0f, 6.0f), RandRange(fxRng_, 0.0f, 6.0f), 0.0f};
        p.rotVel = {RandRange(fxRng_, -9.0f, 9.0f), RandRange(fxRng_, -9.0f, 9.0f), RandRange(fxRng_, -9.0f, 9.0f)};
        p.color = (i % 3 == 0) ? Color4(1.0f, 0.86f, 0.32f, 1.0f) : Color4(1.0f, 0.44f, 0.08f, 1.0f);
        p.size = RandRange(fxRng_, 0.07f, 0.15f) * scale;
        p.lifetime = RandRange(fxRng_, 0.95f, 1.40f);
        p.isSplashDroplet = false;
        activeDebris_.push_back(p);
    }

    activePointLightPos_ = {worldPos.x, worldPos.y + 1.5f, worldPos.z};
    activePointLightRadius_ = 10.5f * scale;
    activePointLightColor_ = {1.0f, 0.54f, 0.14f};
    activePointLightIntensity_ = std::max(activePointLightIntensity_, 3.2f * scale);

    shakeTimer_ = std::max(shakeTimer_, 0.42f);
    shakeMagnitude_ = std::max(shakeMagnitude_, 0.18f * scale);
}

void D3D11Renderer::TriggerSplashEffect(Vec3 worldPos)
{
    WaterSplashAnim sp{};
    sp.pos = {worldPos.x, 0.0f, worldPos.z};
    sp.elapsed = 0.0f;
    sp.duration = 0.9f;
    activeSplashes_.push_back(sp);

    RippleRingAnim r1{};
    r1.pos = {worldPos.x, 0.025f, worldPos.z};
    r1.color = Color4(0.84f, 0.96f, 1.0f, 0.88f);
    r1.startRadius = 0.14f;
    r1.endRadius = 1.85f;
    r1.duration = 0.9f;
    activeRipples_.push_back(r1);

    for (int i = 0; i < 10; ++i)
    {
        float angle = TWO_PI_F * static_cast<float>(i) / 10.0f + RandRange(fxRng_, -0.2f, 0.2f);
        float radialSpeed = RandRange(fxRng_, 1.1f, 2.8f);
        float upSpeed = RandRange(fxRng_, 3.2f, 5.4f);

        DebrisParticle drop{};
        drop.pos = {worldPos.x, 0.12f, worldPos.z};
        drop.vel = {std::cos(angle) * radialSpeed, upSpeed, std::sin(angle) * radialSpeed};
        drop.color = Color4(0.85f, 0.96f, 1.0f, 0.92f);
        drop.size = RandRange(fxRng_, 0.06f, 0.11f);
        drop.lifetime = 0.90f;
        drop.isSplashDroplet = true;
        activeDebris_.push_back(drop);
    }
}

void D3D11Renderer::TriggerDemoSinkingShip(Vec3 worldPos, EShipType shipType, EOrientation orientation)
{
    demoSinking_.worldPos = worldPos;
    demoSinking_.type = shipType;
    demoSinking_.orientation = orientation;
    demoSinking_.state = {};
    demoSinking_.state.initialized = true;
    demoSinking_.state.rollSign = 1.0f;
    demoSinking_.state.pitchSign = -1.0f;
    demoSinking_.active = true;
    TriggerExplosionEffect(worldPos, 0.9f);
}

void D3D11Renderer::UpdateAnimations(float dt)
{
    float clampedDt = std::max(0.0f, std::min(0.1f, dt));
    timeSeconds_ += clampedDt;

    if (shakeTimer_ > 0.0f)
    {
        shakeTimer_ = std::max(0.0f, shakeTimer_ - clampedDt);
        shakeMagnitude_ *= std::exp(-clampedDt * 6.5f);
        if (shakeTimer_ <= 0.0f)
        {
            shakeMagnitude_ = 0.0f;
        }
    }

    for (size_t i = 0; i < activeShells_.size();)
    {
        ShellFlightAnim& s = activeShells_[i];
        s.elapsed += clampedDt;
        float u = std::min(1.0f, s.elapsed / std::max(0.05f, s.duration));

        Vec3 cur{
            s.startPos.x + (s.targetPos.x - s.startPos.x) * u,
            s.startPos.y + (s.targetPos.y - s.startPos.y) * u + 4.0f * s.arcHeight * u * (1.0f - u),
            s.startPos.z + (s.targetPos.z - s.startPos.z) * u
        };

        if (s.elapsed >= s.nextTrailTime)
        {
            s.nextTrailTime = s.elapsed + 0.025f;
            SmokePuff puff{};
            puff.pos = cur;
            puff.vel = {RandRange(fxRng_, -0.15f, 0.15f), RandRange(fxRng_, 0.25f, 0.55f), RandRange(fxRng_, -0.15f, 0.15f)};
            puff.color = Color4(0.78f, 0.80f, 0.84f, 0.62f);
            puff.startScale = 0.07f;
            puff.endScale = 0.24f;
            puff.lifetime = 0.42f;
            activeSmoke_.push_back(puff);
        }

        if (s.elapsed >= s.duration)
        {
            if (s.outcome == EShotOutcome::Miss)
            {
                TriggerSplashEffect(s.targetPos);
            }
            else
            {
                float mult = (s.outcome == EShotOutcome::Sunk || s.outcome == EShotOutcome::PlayerEliminated) ? 1.25f : 1.0f;
                TriggerExplosionEffect(s.targetPos, mult);
            }
            activeShells_.erase(activeShells_.begin() + static_cast<ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    float maxLightIntensity = 0.0f;
    for (size_t i = 0; i < activeExplosions_.size();)
    {
        ExplosionAnim& e = activeExplosions_[i];
        e.elapsed += clampedDt;
        if (e.elapsed >= e.duration)
        {
            activeExplosions_.erase(activeExplosions_.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }
        float lifeLeft = 1.0f - (e.elapsed / e.duration);
        float intensity = 3.2f * e.scale * lifeLeft * lifeLeft;
        if (intensity > maxLightIntensity)
        {
            maxLightIntensity = intensity;
            activePointLightPos_ = {e.pos.x, e.pos.y + 1.5f, e.pos.z};
            activePointLightRadius_ = 10.5f * e.scale;
        }
        ++i;
    }
    activePointLightIntensity_ = maxLightIntensity;

    for (size_t i = 0; i < activeSplashes_.size();)
    {
        activeSplashes_[i].elapsed += clampedDt;
        if (activeSplashes_[i].elapsed >= activeSplashes_[i].duration)
        {
            activeSplashes_.erase(activeSplashes_.begin() + static_cast<ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    for (size_t i = 0; i < activeRipples_.size();)
    {
        activeRipples_[i].elapsed += clampedDt;
        if (activeRipples_[i].elapsed >= activeRipples_[i].duration)
        {
            activeRipples_.erase(activeRipples_.begin() + static_cast<ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    for (size_t i = 0; i < activeDebris_.size();)
    {
        DebrisParticle& p = activeDebris_[i];
        p.elapsed += clampedDt;
        p.vel.y -= 9.8f * clampedDt;
        p.pos = Add3(p.pos, Scale3(p.vel, clampedDt));
        p.rot = Add3(p.rot, Scale3(p.rotVel, clampedDt));

        if (!p.splashedSea && p.pos.y <= 0.0f && p.vel.y < 0.0f)
        {
            p.splashedSea = true;
            RippleRingAnim mini{};
            mini.pos = {p.pos.x, 0.025f, p.pos.z};
            mini.color = Color4(0.85f, 0.95f, 1.0f, 0.65f);
            mini.startRadius = 0.06f;
            mini.endRadius = 0.42f;
            mini.duration = 0.40f;
            activeRipples_.push_back(mini);
        }

        if (p.elapsed >= p.lifetime || p.pos.y < -0.5f)
        {
            activeDebris_.erase(activeDebris_.begin() + static_cast<ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    for (size_t i = 0; i < activeSmoke_.size();)
    {
        SmokePuff& sm = activeSmoke_[i];
        sm.elapsed += clampedDt;
        sm.pos = Add3(sm.pos, Scale3(sm.vel, clampedDt));
        if (sm.elapsed >= sm.lifetime)
        {
            activeSmoke_.erase(activeSmoke_.begin() + static_cast<ptrdiff_t>(i));
        }
        else
        {
            ++i;
        }
    }

    for (auto& kv : sinkingShips_)
    {
        SinkingShipState& st = kv.second;
        if (st.elapsed < 3.5f)
        {
            st.elapsed += clampedDt;
        }
    }

    if (demoSinking_.active)
    {
        demoSinking_.state.elapsed += clampedDt;
        if (demoSinking_.state.elapsed < 2.6f)
        {
            demoSinking_.state.smokeTimer += clampedDt;
            if (demoSinking_.state.smokeTimer >= 0.14f)
            {
                demoSinking_.state.smokeTimer = 0.0f;
                SmokePuff sm{};
                sm.pos = {
                    demoSinking_.worldPos.x + RandRange(fxRng_, -0.9f, 0.9f),
                    0.18f,
                    demoSinking_.worldPos.z + RandRange(fxRng_, -0.25f, 0.25f)
                };
                sm.vel = {RandRange(fxRng_, -0.15f, 0.15f), RandRange(fxRng_, 0.65f, 1.25f), RandRange(fxRng_, -0.15f, 0.15f)};
                sm.color = Color4(0.18f, 0.19f, 0.21f, 0.72f);
                sm.startScale = 0.14f;
                sm.endScale = 0.48f;
                sm.lifetime = 0.95f;
                activeSmoke_.push_back(sm);
            }
        }
    }

    UpdateCameraMatrices();
}

void D3D11Renderer::DrawMesh3D(
    const GpuMesh& mesh,
    const Mat4& world,
    const Color4& tint,
    float isOcean,
    float emissiveBoost,
    float specPower,
    float specStrength,
    bool alphaBlend,
    bool depthWrite,
    bool cullBack)
{
    if (!mesh.vb || !mesh.ib || mesh.indexCount == 0)
    {
        return;
    }

    PerObjectCBData cb{};
    std::memcpy(cb.World, world.m, sizeof(cb.World));
    std::memcpy(cb.ViewProj, viewProj_.m, sizeof(cb.ViewProj));
    cb.TintColor[0] = tint.r;
    cb.TintColor[1] = tint.g;
    cb.TintColor[2] = tint.b;
    cb.TintColor[3] = tint.a;
    cb.PointLightPosAndRadius[0] = activePointLightPos_.x;
    cb.PointLightPosAndRadius[1] = activePointLightPos_.y;
    cb.PointLightPosAndRadius[2] = activePointLightPos_.z;
    cb.PointLightPosAndRadius[3] = activePointLightRadius_;
    cb.PointLightColorAndIntensity[0] = activePointLightColor_.x;
    cb.PointLightColorAndIntensity[1] = activePointLightColor_.y;
    cb.PointLightColorAndIntensity[2] = activePointLightColor_.z;
    cb.PointLightColorAndIntensity[3] = activePointLightIntensity_;
    cb.CameraPos[0] = camEye_.x;
    cb.CameraPos[1] = camEye_.y;
    cb.CameraPos[2] = camEye_.z;
    cb.TimeSeconds = timeSeconds_;
    cb.MaterialParams[0] = isOcean;
    cb.MaterialParams[1] = emissiveBoost;
    cb.MaterialParams[2] = specPower;
    cb.MaterialParams[3] = specStrength;

    context_->UpdateSubresource(cb3D_.Get(), 0, nullptr, &cb, 0, 0);

    UINT stride = sizeof(Vertex3D);
    UINT offset = 0;
    context_->IASetInputLayout(layout3D_.Get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0, 1, mesh.vb.GetAddressOf(), &stride, &offset);
    context_->IASetIndexBuffer(mesh.ib.Get(), DXGI_FORMAT_R32_UINT, 0);

    context_->VSSetShader(vs3D_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, cb3D_.GetAddressOf());
    context_->PSSetShader(ps3D_.Get(), nullptr, 0);
    context_->PSSetConstantBuffers(0, 1, cb3D_.GetAddressOf());

    float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    context_->OMSetBlendState(alphaBlend ? blendAlpha_.Get() : blendOpaque_.Get(), blendFactor, 0xFFFFFFFFu);
    context_->OMSetDepthStencilState(depthWrite ? depthReadWrite_.Get() : depthReadOnly_.Get(), 0);
    context_->RSSetState(cullBack ? rasterCullBack_.Get() : rasterCullNone_.Get());

    context_->DrawIndexed(mesh.indexCount, 0, 0);
}

void D3D11Renderer::RenderShipWithState(
    const ShipInstance& ship,
    Vec3 boardCenter,
    int gridW,
    int gridH,
    uint32_t shipKey,
    const Color4& baseTint,
    bool allowSinkingTrigger)
{
    const GpuMesh& shipMesh = assetGpuMeshes_[static_cast<size_t>(ship.type) % 5];
    Vec3 center = ShipCenterToWorld(boardCenter, gridW, gridH, ship, 0.0f);
    float yaw = (ship.orientation == EOrientation::Vertical) ? (PI_F * 0.5f) : 0.0f;

    float bobY = std::sin(timeSeconds_ * 2.1f + static_cast<float>(shipKey) * 0.7f) * 0.025f;
    float localRoll = std::sin(timeSeconds_ * 1.6f + static_cast<float>(shipKey)) * 0.025f;
    float localPitch = 0.0f;
    Color4 tint = baseTint;
    bool alphaMode = (tint.a < 0.99f);

    if (ship.IsSunk())
    {
        SinkingShipState& st = sinkingShips_[shipKey];
        if (!st.initialized)
        {
            st.initialized = true;
            st.elapsed = allowSinkingTrigger ? 0.0f : 3.1f;
            st.rollSign = ((shipKey & 1u) != 0) ? 1.0f : -1.0f;
            st.pitchSign = ((shipKey & 2u) != 0) ? 1.0f : -1.0f;
            st.burstsTriggered = allowSinkingTrigger ? 0 : 4;
        }

        if (st.elapsed < 3.0f)
        {
            float p = SmoothStep01(st.elapsed / 3.0f);
            localRoll = st.rollSign * (32.0f * PI_F / 180.0f) * p;
            localPitch = st.pitchSign * (24.0f * PI_F / 180.0f) * p;
            bobY = -1.60f * p;
            tint = LerpColor(baseTint, Color4(0.20f, 0.21f, 0.24f, 0.95f), p);

            const float burstThresholds[4] = {0.06f, 0.48f, 0.95f, 1.45f};
            while (st.burstsTriggered < 4 && st.elapsed >= burstThresholds[st.burstsTriggered])
            {
                int segIdx = st.burstsTriggered % std::max(1, static_cast<int>(ship.length));
                Vec3 segWorld = GridCellToWorld(boardCenter, gridW, gridH, ship.GetSegmentCoord(segIdx), 0.12f);
                TriggerExplosionEffect(segWorld, 0.65f);
                ++st.burstsTriggered;
            }

            const GpuMesh& sphereMesh = assetGpuMeshes_[static_cast<size_t>(EMeshAsset::ExplosionSphere)];
            for (int b = 0; b < static_cast<int>(ship.length); ++b)
            {
                Vec3 segW = GridCellToWorld(boardCenter, gridW, gridH, ship.GetSegmentCoord(b), 0.0f);
                float cycle = std::fmod(timeSeconds_ * 0.9f + static_cast<float>(b) * 0.27f, 1.0f);
                float smokeY = 0.15f + cycle * 1.45f;
                float smokeScale = 0.12f + cycle * 0.26f;
                Mat4 smW = Mat4::Multiply(Mat4::Scaling(smokeScale, smokeScale, smokeScale), Mat4::Translation(segW.x, smokeY, segW.z));
                DrawMesh3D(sphereMesh, smW, Color4(0.16f, 0.17f, 0.19f, (1.0f - cycle) * 0.65f * (1.0f - p * 0.4f)), 0.0f, 0.0f, 8.0f, 0.0f, true, false, true);

                float foamScale = 0.22f + 0.18f * std::sin(timeSeconds_ * 5.0f + static_cast<float>(b));
                Mat4 foamW = Mat4::Multiply(Mat4::Scaling(foamScale, 1.0f, foamScale), Mat4::Translation(segW.x, 0.03f, segW.z));
                DrawMesh3D(flatRingMesh_, foamW, Color4(0.90f, 0.97f, 1.0f, (1.0f - p) * 0.72f), 0.0f, 0.15f, 8.0f, 0.0f, true, false, false);
            }
        }
        else
        {
            localRoll = st.rollSign * (14.0f * PI_F / 180.0f);
            localPitch = st.pitchSign * (6.0f * PI_F / 180.0f);
            bobY = -0.30f;
            tint = Color4(0.20f, 0.22f, 0.25f, 0.84f);
            alphaMode = true;
        }
    }

    Mat4 rotLocal = Mat4::Multiply(Mat4::RotationX(localRoll), Mat4::RotationZ(localPitch));
    Mat4 rotWorld = Mat4::Multiply(rotLocal, Mat4::RotationY(yaw));
    Mat4 world = Mat4::Multiply(rotWorld, Mat4::Translation(center.x, center.y + bobY, center.z));

    DrawMesh3D(shipMesh, world, tint, 0.0f, 0.04f, 42.0f, 0.45f, alphaMode, !alphaMode, false);
}

void D3D11Renderer::RenderBurningPlume(Vec3 cellWorld, uint32_t seedHash)
{
    const GpuMesh& sphere = assetGpuMeshes_[static_cast<size_t>(EMeshAsset::ExplosionSphere)];
    for (int k = 0; k < 3; ++k)
    {
        float phase = std::fmod(timeSeconds_ * 0.85f + static_cast<float>(k) * 0.33f + static_cast<float>(seedHash % 17u) * 0.07f, 1.0f);
        float driftX = std::sin(timeSeconds_ * 2.4f + static_cast<float>(k + seedHash)) * 0.09f * phase;
        float driftZ = std::cos(timeSeconds_ * 2.1f + static_cast<float>(k * 3 + seedHash)) * 0.09f * phase;
        float y = 0.20f + phase * 1.15f;
        float sc = 0.09f + phase * 0.18f;

        Color4 col = (phase < 0.28f)
            ? LerpColor(Color4(1.0f, 0.58f, 0.12f, 0.85f), Color4(0.22f, 0.20f, 0.20f, 0.65f), phase / 0.28f)
            : Color4(0.18f, 0.18f, 0.20f, (1.0f - phase) * 0.62f);
        float emissive = (phase < 0.28f) ? (1.0f - phase / 0.28f) * 0.85f : 0.0f;

        Mat4 w = Mat4::Multiply(Mat4::Scaling(sc, sc, sc), Mat4::Translation(cellWorld.x + driftX, y, cellWorld.z + driftZ));
        DrawMesh3D(sphere, w, col, 0.0f, emissive, 8.0f, 0.0f, true, false, true);
    }
}

void D3D11Renderer::RenderBoard3D(
    const BattleshipBoard& board,
    Vec3 boardCenter,
    uint8_t viewerSlot,
    bool isOwnIndividualBoard,
    bool isSharedArena,
    bool revealAll,
    const SectorBounds* highlightSector,
    const GridCoord* hoveredCell,
    bool hoverValidTarget,
    const std::vector<ShotRecord>& shotHistory)
{
    int gw = board.GetWidth();
    int gh = board.GetHeight();
    float halfW = static_cast<float>(gw) * 0.5f;
    float halfH = static_cast<float>(gh) * 0.5f;

    Color4 gridLineColor = isOwnIndividualBoard
        ? Color4(0.24f, 0.65f, 0.88f, 0.52f)
        : Color4(0.32f, 0.78f, 0.95f, 0.55f);

    for (int x = 0; x <= gw; ++x)
    {
        float wx = boardCenter.x - halfW + static_cast<float>(x);
        float thick = (x == 0 || x == gw) ? 0.055f : 0.022f;
        Color4 col = (x == 0 || x == gw) ? Color4(0.45f, 0.85f, 1.0f, 0.85f) : gridLineColor;
        Mat4 w = Mat4::Multiply(Mat4::Scaling(thick, 0.02f, static_cast<float>(gh)), Mat4::Translation(wx, 0.025f, boardCenter.z));
        DrawMesh3D(unitBoxMesh_, w, col, 0.0f, 0.25f, 16.0f, 0.1f, true, false, false);
    }

    for (int y = 0; y <= gh; ++y)
    {
        float wz = boardCenter.z + halfH - static_cast<float>(y);
        float thick = (y == 0 || y == gh) ? 0.055f : 0.022f;
        Color4 col = (y == 0 || y == gh) ? Color4(0.45f, 0.85f, 1.0f, 0.85f) : gridLineColor;
        Mat4 w = Mat4::Multiply(Mat4::Scaling(static_cast<float>(gw), 0.02f, thick), Mat4::Translation(boardCenter.x, 0.025f, wz));
        DrawMesh3D(unitBoxMesh_, w, col, 0.0f, 0.25f, 16.0f, 0.1f, true, false, false);
    }

    if (highlightSector)
    {
        float secW = static_cast<float>(highlightSector->maxX - highlightSector->minX + 1);
        float secH = static_cast<float>(highlightSector->maxY - highlightSector->minY + 1);
        float minWX = boardCenter.x - halfW + static_cast<float>(highlightSector->minX);
        float maxWX = minWX + secW;
        float maxWZ = boardCenter.z + halfH - static_cast<float>(highlightSector->minY);
        float minWZ = maxWZ - secH;
        float midWX = (minWX + maxWX) * 0.5f;
        float midWZ = (minWZ + maxWZ) * 0.5f;

        float pulse = 0.72f + 0.28f * std::sin(timeSeconds_ * 4.0f);
        Color4 secCol(0.15f, 0.95f, 1.0f, 0.92f * pulse);
        Color4 goldCol(1.0f, 0.84f, 0.22f, 0.92f * pulse);

        DrawMesh3D(unitBoxMesh_, Mat4::Multiply(Mat4::Scaling(secW, 0.06f, 0.08f), Mat4::Translation(midWX, 0.055f, maxWZ)), secCol, 0.0f, 0.55f, 16.0f, 0.2f, true, false, false);
        DrawMesh3D(unitBoxMesh_, Mat4::Multiply(Mat4::Scaling(secW, 0.06f, 0.08f), Mat4::Translation(midWX, 0.055f, minWZ)), secCol, 0.0f, 0.55f, 16.0f, 0.2f, true, false, false);
        DrawMesh3D(unitBoxMesh_, Mat4::Multiply(Mat4::Scaling(0.08f, 0.06f, secH), Mat4::Translation(minWX, 0.055f, midWZ)), goldCol, 0.0f, 0.55f, 16.0f, 0.2f, true, false, false);
        DrawMesh3D(unitBoxMesh_, Mat4::Multiply(Mat4::Scaling(0.08f, 0.06f, secH), Mat4::Translation(maxWX, 0.055f, midWZ)), goldCol, 0.0f, 0.55f, 16.0f, 0.2f, true, false, false);
    }

    std::vector<ShipInstance> ships = board.GetVisibleShips(viewerSlot, revealAll);

    for (const ShotRecord& rec : shotHistory)
    {
        if ((rec.outcome == EShotOutcome::Sunk || rec.outcome == EShotOutcome::PlayerEliminated) && rec.revealedShip.placed)
        {
            bool matchesBoard = isSharedArena || (!isOwnIndividualBoard && rec.targetSlot != viewerSlot);
            if (matchesBoard)
            {
                bool alreadyPresent = false;
                for (const ShipInstance& s : ships)
                {
                    if (s.ownerSlot == rec.revealedShip.ownerSlot && s.type == rec.revealedShip.type)
                    {
                        alreadyPresent = true;
                        break;
                    }
                }
                if (!alreadyPresent && (isSharedArena || rec.revealedShip.ownerSlot == rec.targetSlot))
                {
                    ships.push_back(rec.revealedShip);
                }
            }
        }
    }

    uint32_t boardTag = isSharedArena ? 2u : (isOwnIndividualBoard ? 0u : 1u);
    for (const ShipInstance& ship : ships)
    {
        if (!ship.placed)
        {
            continue;
        }
        Color4 shipTint = (ship.ownerSlot == viewerSlot)
            ? Color4(0.62f, 0.72f, 0.82f, 1.0f)
            : GetPlayerSlotAccentColor(ship.ownerSlot, 1.0f);
        uint32_t key = (boardTag << 16) | (static_cast<uint32_t>(ship.ownerSlot) << 8) | static_cast<uint32_t>(ship.type);
        RenderShipWithState(ship, boardCenter, gw, gh, key, shipTint, true);
    }

    const GpuMesh& buoyMesh = assetGpuMeshes_[static_cast<size_t>(EMeshAsset::BuoyMarker)];
    for (int y = 0; y < gh; ++y)
    {
        for (int x = 0; x < gw; ++x)
        {
            GridCoord c{x, y};
            ECellState st = board.GetVisibleCellState(c, viewerSlot, revealAll);
            if (st == ECellState::Miss || st == ECellState::Hit || st == ECellState::Sunk)
            {
                Vec3 cw = GridCellToWorld(boardCenter, gw, gh, c, 0.0f);
                float bob = std::sin(timeSeconds_ * 2.8f + static_cast<float>(x * 5 + y * 7) * 0.4f) * 0.03f;
                Color4 buoyCol = (st == ECellState::Miss)
                    ? Color4(0.84f, 0.94f, 1.0f, 0.95f)
                    : (st == ECellState::Hit ? Color4(1.0f, 0.30f, 0.14f, 1.0f) : Color4(0.72f, 0.16f, 0.16f, 0.92f));
                float emissive = (st == ECellState::Hit) ? 0.45f : 0.12f;

                Mat4 bw = Mat4::Multiply(Mat4::Scaling(0.75f, 0.75f, 0.75f), Mat4::Translation(cw.x, bob, cw.z));
                DrawMesh3D(buoyMesh, bw, buoyCol, 0.0f, emissive, 28.0f, 0.35f, false, true, false);

                if (st == ECellState::Hit)
                {
                    RenderBurningPlume(cw, static_cast<uint32_t>(x * 31 + y * 97));
                }
            }
        }
    }

    if (hoveredCell && board.InBounds(*hoveredCell))
    {
        Vec3 hw = GridCellToWorld(boardCenter, gw, gh, *hoveredCell, 0.045f);
        float pulse = 0.48f + 0.12f * std::sin(timeSeconds_ * 6.5f);
        Color4 curCol = hoverValidTarget
            ? Color4(0.25f, 1.0f, 0.48f, 0.92f)
            : Color4(1.0f, 0.28f, 0.24f, 0.85f);
        Mat4 rw = Mat4::Multiply(Mat4::Scaling(pulse, 1.0f, pulse), Mat4::Translation(hw.x, hw.y, hw.z));
        DrawMesh3D(flatRingMesh_, rw, curCol, 0.0f, 0.65f, 16.0f, 0.2f, true, false, false);
    }
}

void D3D11Renderer::RenderActiveAnimations()
{
    const GpuMesh& projMesh = assetGpuMeshes_[static_cast<size_t>(EMeshAsset::Projectile)];
    const GpuMesh& sphereMesh = assetGpuMeshes_[static_cast<size_t>(EMeshAsset::ExplosionSphere)];

    if (demoSinking_.active)
    {
        ShipInstance demoShip{};
        demoShip.type = demoSinking_.type;
        demoShip.length = static_cast<uint8_t>(GetShipLength(demoSinking_.type));
        demoShip.orientation = demoSinking_.orientation;
        demoShip.placed = true;
        demoShip.hitMask = static_cast<uint8_t>((1u << demoShip.length) - 1u);

        float p = SmoothStep01(demoSinking_.state.elapsed / 3.0f);
        float roll = demoSinking_.state.rollSign * (32.0f * PI_F / 180.0f) * p;
        float pitch = demoSinking_.state.pitchSign * (24.0f * PI_F / 180.0f) * p;
        float y = -1.60f * p;
        float yaw = (demoSinking_.orientation == EOrientation::Vertical) ? (PI_F * 0.5f) : 0.0f;

        Mat4 rotLocal = Mat4::Multiply(Mat4::RotationX(roll), Mat4::RotationZ(pitch));
        Mat4 rotWorld = Mat4::Multiply(rotLocal, Mat4::RotationY(yaw));
        Mat4 w = Mat4::Multiply(rotWorld, Mat4::Translation(demoSinking_.worldPos.x, y, demoSinking_.worldPos.z));
        Color4 col = LerpColor(Color4(0.92f, 0.38f, 0.32f, 1.0f), Color4(0.20f, 0.21f, 0.24f, 0.92f), p);
        DrawMesh3D(assetGpuMeshes_[static_cast<size_t>(demoSinking_.type) % 5], w, col, 0.0f, 0.08f, 32.0f, 0.35f, false, true, false);
    }

    for (const ShellFlightAnim& s : activeShells_)
    {
        float u = std::min(1.0f, s.elapsed / std::max(0.05f, s.duration));
        Vec3 pos{
            s.startPos.x + (s.targetPos.x - s.startPos.x) * u,
            s.startPos.y + (s.targetPos.y - s.startPos.y) * u + 4.0f * s.arcHeight * u * (1.0f - u),
            s.startPos.z + (s.targetPos.z - s.startPos.z) * u
        };
        Vec3 vel{
            (s.targetPos.x - s.startPos.x),
            (s.targetPos.y - s.startPos.y) + 4.0f * s.arcHeight * (1.0f - 2.0f * u),
            (s.targetPos.z - s.startPos.z)
        };
        Vec3 dir = Normalize3(vel);
        float yaw = std::atan2(-dir.z, dir.x);
        float horiz = std::sqrt(dir.x * dir.x + dir.z * dir.z);
        float pitch = std::atan2(dir.y, std::max(0.001f, horiz));

        Mat4 rot = Mat4::Multiply(Mat4::RotationZ(pitch), Mat4::RotationY(yaw));
        Mat4 scale = Mat4::Scaling(1.35f, 1.35f, 1.35f);
        Mat4 world = Mat4::Multiply(Mat4::Multiply(scale, rot), Mat4::Translation(pos.x, pos.y, pos.z));
        DrawMesh3D(projMesh, world, Color4(1.0f, 0.88f, 0.42f, 1.0f), 0.0f, 0.65f, 32.0f, 0.5f, false, true, false);
    }

    for (const ExplosionAnim& e : activeExplosions_)
    {
        float u = std::min(1.0f, e.elapsed / e.duration);
        float radius = (0.18f + 1.32f * std::pow(u, 0.55f)) * e.scale;
        Color4 col;
        float emissive = 0.0f;
        if (u < 0.22f)
        {
            col = LerpColor(Color4(1.0f, 0.98f, 0.82f, 0.96f), Color4(1.0f, 0.52f, 0.08f, 0.90f), u / 0.22f);
            emissive = 1.35f;
        }
        else if (u < 0.58f)
        {
            col = LerpColor(Color4(1.0f, 0.52f, 0.08f, 0.90f), Color4(0.22f, 0.19f, 0.18f, 0.72f), (u - 0.22f) / 0.36f);
            emissive = (1.0f - (u - 0.22f) / 0.36f) * 0.85f;
        }
        else
        {
            float fade = 1.0f - (u - 0.58f) / 0.42f;
            col = Color4(0.16f, 0.16f, 0.17f, fade * 0.72f);
            emissive = 0.0f;
        }

        Mat4 w = Mat4::Multiply(Mat4::Scaling(radius, radius * 0.92f, radius), Mat4::Translation(e.pos.x, e.pos.y + u * 0.65f, e.pos.z));
        DrawMesh3D(sphereMesh, w, col, 0.0f, emissive, 12.0f, 0.1f, true, false, true);
    }

    for (const WaterSplashAnim& sp : activeSplashes_)
    {
        float u = std::min(1.0f, sp.elapsed / sp.duration);
        float colHeight = std::sin(u * PI_F) * 2.15f;
        float colRadius = 0.45f + u * 0.48f;
        float alpha = (1.0f - u) * 0.86f;

        Mat4 w = Mat4::Multiply(Mat4::Scaling(colRadius, std::max(0.05f, colHeight), colRadius), Mat4::Translation(sp.pos.x, 0.0f, sp.pos.z));
        DrawMesh3D(unitCylinderMesh_, w, Color4(0.84f, 0.96f, 1.0f, alpha), 0.0f, 0.30f, 24.0f, 0.35f, true, false, false);
    }

    for (const RippleRingAnim& r : activeRipples_)
    {
        float u = std::min(1.0f, r.elapsed / r.duration);
        float rad = r.startRadius + (r.endRadius - r.startRadius) * std::pow(u, 0.7f);
        Color4 col = r.color;
        col.a *= (1.0f - u);
        Mat4 w = Mat4::Multiply(Mat4::Scaling(rad, 1.0f, rad), Mat4::Translation(r.pos.x, r.pos.y, r.pos.z));
        DrawMesh3D(flatRingMesh_, w, col, 0.0f, 0.35f, 12.0f, 0.1f, true, false, false);
    }

    for (const DebrisParticle& p : activeDebris_)
    {
        if (p.pos.y < -0.05f)
        {
            continue;
        }
        float fade = 1.0f - (p.elapsed / std::max(0.1f, p.lifetime));
        Color4 col = p.color;
        col.a *= fade;
        if (p.isSplashDroplet)
        {
            Mat4 w = Mat4::Multiply(Mat4::Scaling(p.size, p.size * 1.25f, p.size), Mat4::Translation(p.pos.x, p.pos.y, p.pos.z));
            DrawMesh3D(sphereMesh, w, col, 0.0f, 0.25f, 24.0f, 0.4f, true, false, true);
        }
        else
        {
            Mat4 rot = Mat4::Multiply(Mat4::RotationX(p.rot.x), Mat4::RotationY(p.rot.y));
            Mat4 w = Mat4::Multiply(Mat4::Multiply(Mat4::Scaling(p.size, p.size, p.size), rot), Mat4::Translation(p.pos.x, p.pos.y, p.pos.z));
            DrawMesh3D(unitBoxMesh_, w, col, 0.0f, 0.75f * fade, 16.0f, 0.2f, true, false, false);
        }
    }

    for (const SmokePuff& sm : activeSmoke_)
    {
        float u = std::min(1.0f, sm.elapsed / std::max(0.05f, sm.lifetime));
        float sc = sm.startScale + (sm.endScale - sm.startScale) * u;
        Color4 col = sm.color;
        col.a *= (1.0f - u);
        Mat4 w = Mat4::Multiply(Mat4::Scaling(sc, sc, sc), Mat4::Translation(sm.pos.x, sm.pos.y, sm.pos.z));
        DrawMesh3D(sphereMesh, w, col, 0.0f, 0.0f, 8.0f, 0.0f, true, false, true);
    }
}

void D3D11Renderer::Render3DScene(const SceneRenderParams& params)
{
    if (!initialized_)
    {
        return;
    }

    DrawMesh3D(oceanMesh_, Mat4::Identity(), Color4(1.0f, 1.0f, 1.0f, 1.0f), 1.0f, 0.0f, 64.0f, 0.75f, false, true, false);

    if (!params.game || params.game->GetPhase() == EMatchPhase::Lobby)
    {
        float orbit = timeSeconds_ * 0.14f;
        SetCameraOrbit(orbit, 0.54f, 15.5f);
        const EShipType demoTypes[3] = {EShipType::Battleship, EShipType::Carrier, EShipType::Destroyer};
        const Vec3 demoOffsets[3] = {{-2.5f, 0.0f, -1.6f}, {0.5f, 0.0f, 0.8f}, {2.8f, 0.0f, -2.2f}};
        for (int i = 0; i < 3; ++i)
        {
            float bob = std::sin(timeSeconds_ * 1.9f + static_cast<float>(i)) * 0.03f;
            Mat4 w = Mat4::Multiply(
                Mat4::RotationY(0.35f),
                Mat4::Translation(demoOffsets[i].x, bob, demoOffsets[i].z));
            DrawMesh3D(assetGpuMeshes_[static_cast<size_t>(demoTypes[i])], w, Color4(0.68f, 0.76f, 0.85f, 1.0f), 0.0f, 0.04f, 42.0f, 0.45f, false, true, false);
        }
        RenderActiveAnimations();
        return;
    }

    const BattleshipGameLogic& game = *params.game;
    EMatchPhase phase = game.GetPhase();
    EGameRuleMode mode = game.GetRuleMode();
    bool isGameOver = (phase == EMatchPhase::GameOver);

    if (phase == EMatchPhase::Placement)
    {
        const BattleshipBoard& board = (mode == EGameRuleMode::SharedOceanArena)
            ? game.GetSharedBoard()
            : game.GetIndividualBoard(params.localSlot);
        SectorBounds sec = game.GetPlacementBoundsForSlot(params.localSlot);
        const SectorBounds* secPtr = (mode == EGameRuleMode::SharedOceanArena) ? &sec : nullptr;

        RenderBoard3D(
            board,
            GetSingleBoardCenter(),
            params.localSlot,
            true,
            mode == EGameRuleMode::SharedOceanArena,
            false,
            secPtr,
            nullptr,
            true,
            game.GetShotHistory());

        if (params.showPlacementGhost && params.hasHoverCell)
        {
            ShipInstance ghost{};
            ghost.type = params.placementShipType;
            ghost.ownerSlot = params.localSlot;
            ghost.origin = params.hoverCell;
            ghost.orientation = params.placementOrientation;
            ghost.length = static_cast<uint8_t>(GetShipLength(params.placementShipType));
            ghost.placed = true;

            Vec3 ghostWorld = ShipCenterToWorld(GetSingleBoardCenter(), board.GetWidth(), board.GetHeight(), ghost, 0.08f);
            float yaw = (ghost.orientation == EOrientation::Vertical) ? (PI_F * 0.5f) : 0.0f;
            Mat4 w = Mat4::Multiply(Mat4::RotationY(yaw), Mat4::Translation(ghostWorld.x, ghostWorld.y, ghostWorld.z));

            Color4 ghostTint = params.placementGhostValid
                ? Color4(0.20f, 0.96f, 0.42f, 0.58f)
                : Color4(1.0f, 0.22f, 0.20f, 0.58f);
            DrawMesh3D(assetGpuMeshes_[static_cast<size_t>(ghost.type) % 5], w, ghostTint, 0.0f, 0.38f, 24.0f, 0.2f, true, false, false);
        }
    }
    else
    {
        if (mode == EGameRuleMode::SharedOceanArena)
        {
            const BattleshipBoard& shared = game.GetSharedBoard();
            const GridCoord* hoverPtr = (params.hasHoverCell && !isGameOver) ? &params.hoverCell : nullptr;
            bool validFire = hoverPtr && game.CanPlayerFire(params.localSlot, params.selectedTargetSlot, *hoverPtr);

            RenderBoard3D(
                shared,
                GetSingleBoardCenter(),
                params.localSlot,
                false,
                true,
                isGameOver,
                nullptr,
                hoverPtr,
                validFire,
                game.GetShotHistory());
        }
        else
        {
            const BattleshipBoard& ownBoard = game.GetIndividualBoard(params.localSlot);
            const BattleshipBoard& targetBoard = game.GetIndividualBoard(params.selectedTargetSlot);

            RenderBoard3D(
                ownBoard,
                GetLeftBoardCenter(),
                params.localSlot,
                true,
                false,
                true,
                nullptr,
                nullptr,
                false,
                game.GetShotHistory());

            const GridCoord* hoverPtr = (params.hasHoverCell && !isGameOver) ? &params.hoverCell : nullptr;
            bool validFire = hoverPtr && game.CanPlayerFire(params.localSlot, params.selectedTargetSlot, *hoverPtr);

            RenderBoard3D(
                targetBoard,
                GetRightBoardCenter(),
                params.localSlot,
                false,
                false,
                isGameOver,
                nullptr,
                hoverPtr,
                validFire,
                game.GetShotHistory());
        }
    }

    RenderActiveAnimations();
}

void D3D11Renderer::PushQuad2D(
    float x0, float y0, float x1, float y1,
    float u0, float v0, float u1, float v1,
    const Color4& color)
{
    if (batch2D_.size() + 6 > MAX_2D_VERTICES)
    {
        Flush2D();
    }

    Vertex2D vTL{{x0, y0}, {u0, v0}, {color.r, color.g, color.b, color.a}};
    Vertex2D vTR{{x1, y0}, {u1, v0}, {color.r, color.g, color.b, color.a}};
    Vertex2D vBR{{x1, y1}, {u1, v1}, {color.r, color.g, color.b, color.a}};
    Vertex2D vBL{{x0, y1}, {u0, v1}, {color.r, color.g, color.b, color.a}};

    batch2D_.push_back(vTL);
    batch2D_.push_back(vTR);
    batch2D_.push_back(vBR);

    batch2D_.push_back(vTL);
    batch2D_.push_back(vBR);
    batch2D_.push_back(vBL);
}

void D3D11Renderer::DrawRect2D(float x, float y, float w, float h, const Color4& color)
{
    if (w <= 0.0f || h <= 0.0f || color.a <= 0.001f)
    {
        return;
    }
    constexpr float u = (15.0f * 8.0f + 4.0f) / 128.0f;
    constexpr float v = (5.0f * 8.0f + 4.0f) / 48.0f;
    PushQuad2D(x, y, x + w, y + h, u, v, u, v, color);
}

void D3D11Renderer::DrawBorderRect2D(float x, float y, float w, float h, float thickness, const Color4& color)
{
    if (w <= 0.0f || h <= 0.0f || thickness <= 0.0f)
    {
        return;
    }
    DrawRect2D(x, y, w, thickness, color);
    DrawRect2D(x, y + h - thickness, w, thickness, color);
    DrawRect2D(x, y + thickness, thickness, std::max(0.0f, h - 2.0f * thickness), color);
    DrawRect2D(x + w - thickness, y + thickness, thickness, std::max(0.0f, h - 2.0f * thickness), color);
}

float D3D11Renderer::MeasureTextWidth(float scale, const std::string& text) const
{
    float glyphAdv = 8.0f * scale;
    float maxLine = 0.0f;
    float cur = 0.0f;
    for (char ch : text)
    {
        if (ch == '\n')
        {
            maxLine = std::max(maxLine, cur);
            cur = 0.0f;
        }
        else
        {
            cur += glyphAdv;
        }
    }
    return std::max(maxLine, cur);
}

void D3D11Renderer::DrawText2D(float x, float y, float scale, const Color4& color, const std::string& text)
{
    if (text.empty() || scale <= 0.0f || color.a <= 0.001f)
    {
        return;
    }

    float glyphSize = 8.0f * scale;
    float curX = std::floor(x);
    float curY = std::floor(y);

    for (unsigned char uch : text)
    {
        if (uch == '\n')
        {
            curX = std::floor(x);
            curY += std::floor(glyphSize * 1.28f);
            continue;
        }

        if (uch < 32 || uch > 126)
        {
            uch = '?';
        }

        int idx = static_cast<int>(uch) - 32;
        if (idx > 0)
        {
            int col = idx % 16;
            int row = idx / 16;
            float u0 = static_cast<float>(col * 8) / 128.0f;
            float v0 = static_cast<float>(row * 8) / 48.0f;
            float u1 = static_cast<float>((col + 1) * 8) / 128.0f;
            float v1 = static_cast<float>((row + 1) * 8) / 48.0f;
            PushQuad2D(curX, curY, curX + glyphSize, curY + glyphSize, u0, v0, u1, v1, color);
        }

        curX += glyphSize;
    }
}

bool D3D11Renderer::DrawButton2D(
    int id,
    float x,
    float y,
    float w,
    float h,
    const std::string& label,
    bool hovered,
    bool active)
{
    (void)id;

    Color4 bg = active
        ? Color4(0.14f, 0.44f, 0.34f, 0.95f)
        : (hovered ? Color4(0.16f, 0.32f, 0.52f, 0.95f) : Color4(0.08f, 0.16f, 0.28f, 0.90f));
    Color4 border = active
        ? Color4(0.35f, 0.96f, 0.62f, 1.0f)
        : (hovered ? Color4(0.45f, 0.86f, 1.0f, 1.0f) : Color4(0.24f, 0.46f, 0.68f, 0.90f));
    Color4 textCol = active
        ? Color4(0.95f, 1.0f, 0.92f, 1.0f)
        : (hovered ? Color4(1.0f, 0.98f, 0.84f, 1.0f) : Color4(0.88f, 0.94f, 1.0f, 1.0f));

    DrawRect2D(x, y, w, h, bg);
    DrawBorderRect2D(x, y, w, h, hovered ? 2.0f : 1.5f, border);

    float scale = (h >= 34.0f) ? 1.75f : 1.5f;
    float tw = MeasureTextWidth(scale, label);
    if (tw > w - 12.0f && tw > 1.0f)
    {
        scale *= (w - 12.0f) / tw;
        tw = MeasureTextWidth(scale, label);
    }
    float tx = x + (w - tw) * 0.5f;
    float ty = y + (h - 8.0f * scale) * 0.5f;

    DrawText2D(tx + 1.0f, ty + 1.0f, scale, Color4(0.0f, 0.0f, 0.0f, 0.72f), label);
    DrawText2D(tx, ty, scale, textCol, label);

    return hovered;
}

void D3D11Renderer::Flush2D()
{
    if (!initialized_ || batch2D_.empty())
    {
        return;
    }

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (SUCCEEDED(context_->Map(vb2D_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
    {
        std::memcpy(mapped.pData, batch2D_.data(), batch2D_.size() * sizeof(Vertex2D));
        context_->Unmap(vb2D_.Get(), 0);
    }

    UIViewportCBData uicb{};
    uicb.ViewportSize[0] = static_cast<float>(width_);
    uicb.ViewportSize[1] = static_cast<float>(height_);
    context_->UpdateSubresource(cb2D_.Get(), 0, nullptr, &uicb, 0, 0);

    UINT stride = sizeof(Vertex2D);
    UINT offset = 0;
    context_->IASetInputLayout(layout2D_.Get());
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetVertexBuffers(0, 1, vb2D_.GetAddressOf(), &stride, &offset);

    context_->VSSetShader(vs2D_.Get(), nullptr, 0);
    context_->VSSetConstantBuffers(0, 1, cb2D_.GetAddressOf());
    context_->PSSetShader(ps2D_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, fontSrv_.GetAddressOf());
    context_->PSSetSamplers(0, 1, pointSampler_.GetAddressOf());

    float blendFactor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    context_->OMSetBlendState(blendAlpha_.Get(), blendFactor, 0xFFFFFFFFu);
    context_->OMSetDepthStencilState(depthDisabled_.Get(), 0);
    context_->RSSetState(rasterCullNone_.Get());

    context_->Draw(static_cast<UINT>(batch2D_.size()), 0);
    batch2D_.clear();
}

} // namespace Battleship
