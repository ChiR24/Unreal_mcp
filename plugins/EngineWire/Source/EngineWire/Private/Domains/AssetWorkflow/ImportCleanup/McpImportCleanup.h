// Copyright (c) 2025 EngineWire Contributors
// Interchange cleanup (manage_asset audit_import, clean_import): what an import leaves wrong, judged per asset, and the
// fixes that put it right, proved by judging again. Static meshes: faces wound against their neighbours or parts inside
// out, degenerate faces kept, edges of three faces, a size in the wrong unit, a pivot off the mesh, no UVs, no lightmap
// UVs where static lighting needs them, no simple collision, empty material slots, a dense mesh without Nanite.
// Textures: a normal map or mask read as colour, a size that is not a power of two or past the project's limit, the
// same picture imported twice. Every asset: the naming convention for its class.
#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
struct FMeshDescription;
class UEngineWireSubsystem;
class UObject;
class UStaticMesh;
class UTexture2D;

namespace McpImportCleanup {
struct FFinding {
  FString Asset;
  FString Rule;
  bool bError = true; // an error fails the audit; a warning is reported beside it
  bool bFixable = false;
  FString Detail;
};

struct FSpec {
  double MinSizeCm = 1.0;      // a mesh smaller than this was likely authored in metres
  double MaxSizeCm = 100000.0; // and one larger than this in millimetres or centimetres read as metres
  int32 MaxTextureSize = 4096;
  int32 NaniteTriangles = 100000;
  bool bStaticLighting = true;
  bool bNaming = true;
};

// ---- Pure ----

// Per triangle, whether to reverse it so each part is wound one way (faces agree across every edge two of them share)
// and each closed part encloses a positive volume; an open part keeps the winding most of its faces have. Corners at
// one place (to 0.01 cm) are one; an edge of three or more faces does not carry the winding across.
TArray<bool> Orient(const TArray<FVector3f> &Positions, const TArray<int32> &Corners);

// Simple collision made for a mesh is one convex of at most this many vertices, which keeps it cheap for physics.
constexpr int32 MaxHullVertices = 32;

// The points of the convex hull around Points, at most MaxVertices of them: past that, the farthest along MaxVertices
// directions spread over the sphere. Empty when the points enclose no volume.
TArray<FVector> HullPoints(const TArray<FVector> &Points, int32 MaxVertices);

// The prefix the naming convention gives a class (StaticMesh SM_, SkeletalMesh SK_, Skeleton SKEL_, PhysicsAsset PHYS_,
// Texture2D T_, Material M_, MaterialInstanceConstant MI_, MaterialFunction MF_, AnimSequence A_, SoundWave S_,
// Blueprint BP_); empty when it has none.
FString PrefixFor(const FString &ClassName);

// Name with the prefix: spaces and characters an asset name cannot hold become underscores, a wrong-case or other
// class's prefix is dropped, so "sm chair-01" as a static mesh is SM_chair_01.
FString ConventionalName(const FString &Name, const FString &Prefix);

enum class ERole : uint8 { Color, Normal, Mask };
// What a texture holds, from its name's last part: _N, _Nrm, _Normal a normal map; _ORM, _ARM, _R, _M, _AO, _Rough,
// _Roughness, _Metal, _Metallic, _Mask, _H, _Height, _Disp a linear mask; else colour.
ERole RoleOf(const FString &Name);

// The factor that brings a mesh of this largest size into range: 1 when it is in range, 100 (metres) or 0.01 (read as
// metres) when that lands it in range, 0 when nothing simple does.
double UnitScale(double MaxSize, const FSpec &Spec);

// ---- Editor ----

// The findings for one asset (static meshes, textures and, by name, every asset).
void Judge(UObject *Asset, const FSpec &Spec, TArray<FFinding> &Out);
// Textures with the same source picture: every one after the first is a duplicate of it (Detail names the first).
void JudgeDuplicates(const TArray<UTexture2D *> &Textures, TArray<FFinding> &Out);

// Reverses the faces of Description that Orient picks, returning how many: a corner only reversed faces use turns its
// normal and tangent round, one shared with kept faces has them cleared for the build to compute again.
int32 Reorient(FMeshDescription &Description);

// Fixes Rules on a static mesh or texture in place; Changes gets one line per change. Returns the rules it fixed.
TArray<FString> FixMesh(UStaticMesh *Mesh, const TSet<FString> &Rules, const FSpec &Spec, TArray<FString> &Changes);
TArray<FString> FixTexture(UTexture2D *Texture, const TSet<FString> &Rules, const FSpec &Spec, TArray<FString> &Changes);

// The request's spec (minSizeCm, maxSizeCm, maxTextureSize, naniteTriangles, staticLighting, naming).
FSpec SpecOf(const TSharedPtr<FJsonObject> &Payload);
// The assets named by paths and under folder (recursive), loaded, at most maxAssets; false with OutError and OutCode.
bool Gather(const TSharedPtr<FJsonObject> &Payload, TArray<UObject *> &Out, FString &OutError, FString &OutCode);
// Judge over every asset, duplicates among their textures included.
TArray<FFinding> JudgeAll(const TArray<UObject *> &Assets, const FSpec &Spec);
// verdict (fail while any error stands), errors, warnings, fixable, assets, rules {rule: {errors, warnings, fixable}}
// and findings (at most Max).
TSharedPtr<FJsonObject> ReportOf(const TArray<FFinding> &Findings, int32 Assets, int32 Max);

bool HandleAuditImport(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCleanImport(UEngineWireSubsystem *Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
                       TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpImportCleanup
