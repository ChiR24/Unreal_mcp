// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Structure/McpSupportGraph.h"

class FGeometryCollection;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UGeometryCollection;
class UGeometryCollectionComponent;
class UStaticMeshComponent;

// Destruction and structural collapse (animation_physics verify_destruction, make_destructible, test_collapse). A
// geometry collection is read as a structure: its leaf pieces, the contacts that glue them (the proximity the engine's
// fracture tools compute, with contact areas, which make_destructible stores as the connection graph Chaos simulates),
// and what holds it up (anchored pieces, and pieces resting on the ground beneath a placed collection). McpSupportGraph
// then says what falls as soon as the glue breaks and which pieces hold the rest.
namespace McpDestruction
{
struct FPiece
{
	int32 Bone = INDEX_NONE;
	FString Name;
	double Mass = 0.0;    // kg
	double Volume = 0.0;  // cm3
	FBox Bounds = FBox(ForceInit);  // world space when placed, else the collection's own
	bool bAnchored = false;
	bool bGround = false;  // rests on the ground beneath (placed only)
};

struct FModel
{
	FString Collection;
	TArray<FPiece> Pieces;
	TArray<TPair<int32, int32>> Contacts;  // indices into Pieces
	TArray<double> ContactArea;            // cm2, per contact
	int32 Bones = 0;
	int32 Clusters = 0;
	int32 Levels = 0;
	bool bPlaced = false;
	bool bClustering = true;
	bool bStoredGraph = false;  // the collection keeps the connection graph Chaos uses; else Chaos builds one at start
	int32 StoredConnections = 0;
	bool bRemoveOnBreak = false;
	bool bRemoveOnSleep = false;
	FString DamageModel;  // thresholds or material_strength
	TArray<float> Thresholds;
	double TensileMPa = -1.0;
	double TotalMass = 0.0;
	double TotalVolume = 0.0;

	int32 Find(const FString& NameOrBone) const;
};

/** Reads Asset's pieces; Component (null for the asset alone) places them in its world, gives its own settings and
 *  probes the ground under each piece within GroundCm. False with Error when the collection has no geometry. */
bool Read(const UGeometryCollection& Asset, const UGeometryCollectionComponent* Component, double GroundCm, FModel& Out, FString& Error);

/** Each bone's transform in the collection's space. */
TArray<FTransform> GlobalTransforms(const FGeometryCollection& Collection);

/** The support graph of Model; Removed (a piece index) is taken out with its contacts. */
McpSupportGraph::FGraph Graph(const FModel& Model, int32 Removed = INDEX_NONE);

/** Cuts each piece wider than MinCm into Cells Voronoi cells named after their source piece (none without a registered cutter),
 *  then hangs every leaf straight from the root. Answers the cells made. */
int32 Cut(FGeometryCollection& Collection, int32 Cells, double MinCm, int32 Seed);

/** The engine's proximity, with contact areas, kept as the connection graph Chaos simulates: corner and edge touches
 *  (under 2 cm2 of contact area) do not glue. */
void Glue(FGeometryCollection& Collection);

// Validate every input before creating a package. An instance batch cannot be converted as a single piece.
bool CheckSource(const UStaticMeshComponent& Component, FString& Error, FString& Code);
bool AppendSource(const UStaticMeshComponent& Component, const FTransform& Reference, UGeometryCollection& Asset, FGeometryCollection& Collection);

// Every root bone of Collection put under one new root named RootName, the bones' own names kept.
void ClusterUnderNewRoot(FGeometryCollection& Collection, FName RootName);

/** verify_destruction's answer for Model: verdict, problems, notes and the facts read. */
TSharedPtr<FJsonObject> Verify(const FModel& Model, int32 MaxBearing);

bool HandleVerifyDestruction(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeDestructible(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTestCollapse(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpDestruction
