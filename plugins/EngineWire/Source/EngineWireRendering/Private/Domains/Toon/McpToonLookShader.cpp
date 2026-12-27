// Copyright (c) 2025 EngineWire Contributors
// The toon look's shader (McpToonLook.h): one Custom HLSL expression, the same text for the look and its probe, which
// writes what the look reads instead of drawing it. Scene colour comes in through a SceneTexture expression (which maps
// the view to the post-process input itself); depth and normals are read at neighbouring pixels in the scene-texture
// space GetSceneTextureUV gives, whose pixel is View.BufferSizeAndInvSize.zw. The SceneTexture expression hands scene
// colour over with the pre-exposure taken out, and the engine puts it back on what the material returns, so the bands
// are worked in the light's own units whatever the exposure.
#include "Domains/Toon/McpToonLook.h"

namespace McpToonLook {
namespace {
// The per-band lerp chain and the edge terms, shared by the look and the probe.
const TCHAR *const Common = TEXT(R"HLSL(
float2 UV = GetSceneTextureUV(Parameters);
float2 Px = View.BufferSizeAndInvSize.zw;
float3 Lit = Color.rgb;
float Depth = SceneTextureLookup(UV, PPI_SceneDepth, false).r;
bool Sky = Depth > 1.0e7;
const float3 Y = float3(0.2126, 0.7152, 0.0722);
float BaseY = max(dot(Base.rgb, Y), 0.02);
float S = log2(max(dot(Lit, Y), 1e-10) / BaseY);
// The colour of the light received: lit over base per channel, at unit luminance.
float3 Received = Lit / max(Base.rgb, 0.02);
float3 Hue = Received / max(dot(Received, Y), 1e-10);
float T[5] = { T0, T1, T2, T3, T4 };
float L[6] = { L0, L1, L2, L3, L4, L5 };
float3 C[6] = { C0.rgb, C1.rgb, C2.rgb, C3.rgb, C4.rgb, C5.rgb };
int N = clamp((int)round(Bands), 1, 6);
float Q = L[0];
float3 Tint = C[0];
float Band = 0;
for (int I = 0; I < 5; ++I)
{
    if (I < N - 1)
    {
        float W = saturate((S - T[I]) / max(Softness, 1e-4) + 0.5);
        Q = lerp(Q, L[I + 1], W);
        Tint = lerp(Tint, C[I + 1], W);
        Band += S >= T[I] ? 1 : 0;
    }
}
// Edges. Depth: the second difference of 1/z over +-w pixels (zero on any plane), over 1/z, kept only on the nearer
// side of a jump, so a silhouette is drawn w pixels wide on the object in front. Normals: 1 - the least cosine to the
// normals +-round(w/2) pixels away, drawn on both sides of a fold, so it too is about w pixels wide.
float Wd = max(Width, 1);
float Hn = max(round(Wd * 0.5), 1);
float Inv0 = 1.0 / max(Depth, 1.0);
float3 N0 = normalize(SceneTextureLookup(UV, PPI_WorldNormal, false).xyz + 1e-6);
float DepthTerm = 0, NormalTerm = 0;
float2 Axis[2] = { float2(1, 0), float2(0, 1) };
for (int K = 0; K < 2; ++K)
{
    // Worked out before the calls: UE 5.9 looks among the words of a call for the picture it reads, and took the K, 0, for scene colour.
    float2 Far = Axis[K] * Wd * Px;
    float2 Fold = Axis[K] * Hn * Px;
    float InvA = 1.0 / max(SceneTextureLookup(UV + Far, PPI_SceneDepth, false).r, 1.0);
    float InvB = 1.0 / max(SceneTextureLookup(UV - Far, PPI_SceneDepth, false).r, 1.0);
    // Negative on the nearer side of a jump (1/z bulges up there), positive on the farther.
    DepthTerm = max(DepthTerm, max(2 * Inv0 - InvA - InvB, 0) / Inv0);
    float3 NA = normalize(SceneTextureLookup(UV + Fold, PPI_WorldNormal, false).xyz + 1e-6);
    float3 NB = normalize(SceneTextureLookup(UV - Fold, PPI_WorldNormal, false).xyz + 1e-6);
    NormalTerm = max(NormalTerm, 1 - min(dot(N0, NA), dot(N0, NB)));
}
float Edge = Outline * max((DepthEdges > 0.5 && DepthTerm > DepthT) ? 1.0 : 0.0, (NormalEdges > 0.5 && NormalTerm > NormalT) ? 1.0 : 0.0);
Edge *= Sky ? 0 : 1;
)HLSL");

// The outline colour is given in the frame's exposed units, so 0.18 is middle grey on screen whatever the light: the
// light that shows as that colour is it over the exposure the tone mapper applies (the eye adaptation value).
const TCHAR *const LookTail = TEXT(R"HLSL(
// Painted flat: the base colour lit by the band's light colour, at the band's light (its luminance base * 2^level). A
// black base colour (light from an emissive surface) has no colour to light: it is painted in the light's own colour.
float3 Paint = max(Base.rgb, 0) * Tint;
float3 Dir = dot(Paint, Y) > 1e-6 ? Paint : Tint;
float3 Toon = Dir * (BaseY * exp2(Q) / max(dot(Dir, Y), 1e-10));
float3 InkLight = float3(InkR, InkG, InkB) / max(Exposure.r, 1e-20);
float3 Out = Sky ? Color.rgb : lerp(Toon, InkLight, Edge);
return Out + 0 * (Dummy.r);
)HLSL");

// Probe channel 0: s (stops, raw), the band, the depth term; channel 1: the normal term, the custom stencil,
// and 1 on surfaces; channel 2: the colour of the light received, at unit luminance. Written replacing the tone mapper, so a float capture of the final colour reads them as written.
const TCHAR *const ProbeTail = TEXT(R"HLSL(
float Stencil = SceneTextureLookup(UV, PPI_CustomStencil, false).r;
float3 Out = Channel < 0.5 ? float3(S, Band / 8, DepthTerm) : Channel < 1.5 ? float3(NormalTerm, Stencil / 255, Sky ? 0 : 1) : Hue;
return Out + 0 * (Dummy.r);
)HLSL");
} // namespace

FString ShaderCode(bool bProbe) { return FString(Common) + (bProbe ? ProbeTail : LookTail); }
} // namespace McpToonLook
