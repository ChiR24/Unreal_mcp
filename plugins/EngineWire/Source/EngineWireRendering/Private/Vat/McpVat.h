// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Vertex animation textures (VAT: the Houdini and AnimToTexture way of playing a skinned or simulated animation on a
// static mesh, for crowds and baked effects): each vertex reads its offset from the rest pose, and its normal, from a
// texture row per frame, through a lookup UV that lands on its texel. The layout, the checks on such a texture, mesh and
// its bounds, and a bake of a skeletal mesh's animation. The judge is pure; McpVatAsset.cpp reads and writes the engine.

#include "CoreMinimal.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpVat
{
// Vertex v of frame f sits at column v % Width, row f * RowsPerFrame + v / Width (a frame wraps onto more rows when the
// mesh has more vertices than a row holds).
struct FLayout
{
	int32 Vertices = 0, Frames = 0, Width = 0, RowsPerFrame = 1;
	int32 Height() const { return Frames * RowsPerFrame; }
	FIntPoint Texel(int32 Vertex, int32 Frame) const { return FIntPoint(Vertex % Width, Frame * RowsPerFrame + Vertex / Width); }
	/** The lookup UV of a vertex: its texel centre on frame 0 (the material adds Frame * RowsPerFrame / Height to v). */
	FVector2f Lookup(int32 Vertex) const { return FVector2f((Vertex % Width + 0.5f) / Width, (Vertex / Width + 0.5f) / Height()); }
};
FLayout LayoutFor(int32 Vertices, int32 Frames, int32 MaxWidth = 4096);

// A baked animation: rest positions and per-frame offsets from them and normals, Frames * Vertices of each.
struct FBake
{
	FLayout Layout;
	double FrameRate = 30.0;
	int32 AnimationFrames = 0;  // frames the whole animation spans at FrameRate; more than Layout.Frames when maxFrames cut it
	TArray<FVector3f> Rest, Offsets, Normals;
};

// A texture as the checks need it.
struct FTextureFacts
{
	FString Path, Compression;
	FString SourceFormat; // the source's texel format by name (TSF_...)
	bool bDecoded = false; // its texels read (asked for, and a format below)
	int32 Width = 0, Height = 0;
	bool bFloat = false, bEightBit = false, bSRGB = false, bMips = false, bNearest = false, bResized = false;
};

// A static mesh as the checks need it: its lookup UVs (on channel Channel) and bounds.
struct FMeshFacts
{
	FString Path;
	int32 Channel = -1, Channels = 0;
	bool bFullPrecisionUVs = false, bNanite = false;
	TArray<FVector2f> Lookups;
	FBox Rest = FBox(ForceInit), Bounds = FBox(ForceInit);
};

struct FLimits
{
	double ToleranceCm = 0.5;
};

/** The checks on a position texture (with its decoded offsets' range), a normal texture and the mesh reading them;
 *  Drift (per frame, cm) compares the texture against the animation it was baked from. Any may be null. */
TSharedPtr<FJsonObject> Verify(const FTextureFacts* Position, const FBox* OffsetRange, const FTextureFacts* Normal, const FMeshFacts* Mesh,
	const TArray<double>* Drift, const FLimits& Limits);
/** Each frame's largest distance (cm) between the offsets Read from a texture laid out as Layout and Truth's. */
TArray<double> Drift(const FLayout& Layout, const TArray<FVector3f>& Read, const FBake& Truth);

// The engine side (McpVatAsset.cpp, McpVatMaterial.cpp).
/** The skeletal mesh's LOD 0 skinned through Animation at FrameRate: rest, offsets and normals; empty with Error. */
bool Bake(class USkeletalMesh& Mesh, class UAnimSequence& Animation, double FrameRate, int32 MaxFrames, FBake& Out, FString& Error);
/** The texture's settings and, given OutValues, its source texels' RGB (Width * Height, row by row) and their range. */
FTextureFacts ReadTexture(class UTexture2D& Texture, TArray<FVector3f>* OutValues, FBox* OutRange);
FMeshFacts ReadMesh(class UStaticMesh& Mesh, int32 Channel);
class UTexture2D* WriteTexture(const FString& Package, const FLayout& Layout, const TArray<FVector3f>& Values);
class UStaticMesh* WriteMesh(const FString& Package, class USkeletalMesh& Source, const FBake& Bake, class UMaterialInterface* Material, int32& OutChannel);
class UMaterial* WriteMaterial(const FString& Package, class UTexture2D& Position, class UTexture2D* Normal, const FBake& Bake, int32 Channel);

bool HandleVerifyVertexAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeVertexAnimation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpVat
