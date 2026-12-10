// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Skeleton/SkinWeights/McpSkeletonSkinWeightSource.h"
#include "Rig/McpAutoRig.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

class USkeletalMesh;

namespace McpAutoRig
{
/** A skeletal mesh, its LOD 0 source surface and weights, and its reference skeleton. */
struct FTarget
{
	USkeletalMesh* Mesh = nullptr;
	McpSkinSource::FSourceMesh Source;
	FSurface Surface;
	FSkeleton Skeleton;
};
/** Loads skeletalMeshPath (and profile) from the payload; bForWrite refuses engine content. */
bool LoadTarget(const TSharedPtr<FJsonObject>& Payload, bool bForWrite, FTarget& Out, FString& Why, FString& Code);
/** A string array field of Payload as names. */
TArray<FName> NamesOf(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field);
/** The deformation sweep's and the weight audit's options from the payload. */
FSweepOptions ReadSweep(const TSharedPtr<FJsonObject>& Payload);
FAuditOptions ReadAudit(const TSharedPtr<FJsonObject>& Payload);
/** Saves Mesh unless save is false; Result gets saved. */
bool SaveMesh(USkeletalMesh* Mesh, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result);
/** The source weights as influences on the skeleton's bone indices. */
TArray<TArray<FInfluence>> WeightsOf(const FTarget& T);

bool HandleSolveSkinWeights(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFitSkeleton(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAuditSkinWeights(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAssembleModularRig(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpAutoRig
