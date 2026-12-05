// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Sparse volume textures (the engine's OpenVDB import target, the volumes EmberGen and Houdini export): what a frame
// holds, the checks on a sequence of them and on the Heterogeneous Volume that plays them, and the procedural volumes
// make_sparse_volume writes. The judge and the generator are pure; McpVolumeAsset.cpp reads and writes the engine.

#include "CoreMinimal.h"
#include "Math/Float16.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpVolume
{
// Per-component minimum and maximum of two voxel coordinates (not every 5.x FIntVector has ComponentMin and ComponentMax).
inline FIntVector Lower(const FIntVector& A, const FIntVector& B) { return FIntVector(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y), FMath::Min(A.Z, B.Z)); }
inline FIntVector Upper(const FIntVector& A, const FIntVector& B) { return FIntVector(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y), FMath::Max(A.Z, B.Z)); }

// One frame as the streaming system holds it: its occupied pages (16^3 voxel tiles) at full resolution and over all
// mips, its voxel bounds, and the GPU memory its tiles take when resident.
struct FFrame
{
	int32 Pages = 0;
	int32 AllPages = 0;
	FIntVector Min = FIntVector::ZeroValue;
	FIntVector Max = FIntVector::ZeroValue;
	double Bytes = 0.0;
};

struct FSequence
{
	FIntVector Resolution = FIntVector::ZeroValue;
	int32 Mips = 0;
	FString FormatA, FormatB;
	int32 BytesPerVoxel = 0;
	bool bFullPrecision = false;
	double PoolFactor = 3.0;
	TArray<FFrame> Frames;
};

// The Heterogeneous Volume that plays a sequence, as far as the checks need it.
struct FPlayer
{
	FString Actor;
	bool bVolumeMaterial = false;
	FString MaterialVolume; // the sparse volume texture its material samples, empty when none
	FIntVector Resolution = FIntVector::ZeroValue;
	double StartFrame = 0.0, EndFrame = 0.0, FrameRate = 0.0, StepFactor = 1.0;
	bool bPlaying = false;
	FVector Scale = FVector::OneVector;
	bool bRendererOn = true;
};

struct FLimits
{
	double BudgetMb = 128.0;
	double DropRatio = 0.5;
	double BoundsJump = 0.25;
	double MaxStepFactor = 2.0;
	double MaxStretch = 2.0;
};

/** The checks on a sequence and, given one, the volume that plays it (Volume is that sequence's path). */
TSharedPtr<FJsonObject> Verify(const FSequence& Sequence, const FPlayer* Player, const FString& Volume, const FLimits& Limits);

// The procedural volumes: a smoke plume rising and spreading from its base, or a still cumulus cloud. Density 0 to 1,
// x fastest then y then z, Resolution^3 voxels.
enum class EShape : uint8 { Plume, Cloud };
TArray<float> Density(EShape Shape, int32 Resolution, int32 Frame, int32 Frames, int32 Seed, double Strength);

// A frame's voxels cropped to the bounds [Min, Max) of those it holds (Max is Min when it holds none), at half precision.
struct FCrop
{
	FIntVector Min, Max;
	TArray64<FFloat16> Voxels;
};

FCrop Crop(const TArray<float>& Voxels, int32 Resolution);

// The engine side (McpVolumeAsset.cpp).
bool ReadSequence(class UStreamableSparseVolumeTexture& Texture, FSequence& Out);
FPlayer ReadPlayer(class AActor& Actor);
/** A new sparse volume texture at the asset path Package (animated when Frames > 1) holding Shape; null with Error. */
class UStreamableSparseVolumeTexture* WriteVolume(const FString& Package, EShape Shape, int32 Resolution, int32 Frames, int32 Seed, double Strength, FString& Error);
/** A Volume material instance sampling Texture beside it, played by a new Heterogeneous Volume; null with Error. */
class AActor* PlaceVolume(class UStreamableSparseVolumeTexture& Texture, const FVector& Location, double VoxelSize, double FrameRate, FString& Error);

bool HandleVerifySparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeSparseVolume(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpVolume
