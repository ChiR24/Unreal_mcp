// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "GeometryCollection/ManagedArrayCollection.h" // a struct from 5.1, a class before: included, not declared

class FJsonObject;
class FMcpBridgeWebSocket;
class AActor;
class UChaosClothAsset;
class UDataflow;
class UEngineWireSubsystem;
class UStaticMesh;
class UWorld;
struct FChaosClothSimulationModel;
namespace UE::Geometry { class FDynamicMesh3; }

// Chaos Cloth assets (animation_physics verify_cloth_asset, make_cloth_asset). The checks read what the cloth solver
// is fed: the asset's simulation model (one welded triangle mesh per LOD, its weight maps and vertex sets) and the
// LOD's config properties. A vertex is kinematic exactly where the solver makes it so: its MaxDistance (the weighted
// property over its weight map) is under 0.1 cm, or it is in the KinematicVertices3D set.
namespace McpCloth
{
// The verdict of a cloth asset's LODs: problems (empty, bad_index, non_finite, degenerate, sliver, frozen), notes
// (unpinned, unused_vertices, islands, no_collision, lod_grows) and one row per LOD.
TSharedPtr<FJsonObject> Verify(const FString& Asset, const TArray<TSharedRef<const FManagedArrayCollection>>& Lods, const FChaosClothSimulationModel& Model, double MaxAspectRatio,
	bool bHasPhysicsAsset);

// A one-LOD cloth collection from a surface: the sim mesh (welded on position), the same mesh rendered, both bound to
// the root bone, the engine's default cloth config, a MaxDistance map (0 for the vertices in the top PinPercent of the
// height, or of the width from the left (-X) with bPinLeft; 1 elsewhere, over a range of 0 to MaxDistanceCm) and
// tethers from it. OutPinned counts the pinned vertices.
TSharedRef<FManagedArrayCollection> MakeCollection(const UE::Geometry::FDynamicMesh3& Surface, const FString& MaterialPath, double PinPercent, bool bPinLeft, double MaxDistanceCm,
	int32& OutPinned);

// The MaxDistance weights of cloth vertices at Positions: 0 (pinned) for those in the top PinPercent of the height, or
// of the width from the left (-X) with bPinLeft; 1 elsewhere. Returns how many are pinned.
int32 PinWeights(TConstArrayView<FVector3f> Positions, double PinPercent, bool bPinLeft, TArray<float>& OutWeights);

// The asset placed in World on a new actor (labelled ActorName) whose root is a cloth component.
AActor* PlaceCloth(UWorld& World, UChaosClothAsset& Asset, const FString& ActorName, const FVector& Location);

// Dataflow cloth (verify_cloth_dataflow, make_cloth_dataflow). A cloth asset built from a Dataflow graph is checked
// as the graph stands: a cloth terminal fed by a chain of nodes whose collection inputs are wired, the graph evaluated
// afresh without node errors, the asset matching what the graph makes now (not stale), and verify_cloth_asset's checks
// on that fresh result.
TSharedPtr<FJsonObject> VerifyDataflow(UChaosClothAsset& Asset, double MaxAspectRatio);

// Evaluates Graph's terminal node Terminal and sets its result on Owner, gathering the nodes' errors and warnings
// ("Node: text"). False when there is no such terminal or it is turned off.
bool EvaluateDataflow(UDataflow& Graph, FName Terminal, UObject& Owner, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

// Builds into Graph the chain Static Mesh Import, Weight Map (MaxDistance), Simulation Default Config, Max Distance
// Config (0 to MaxDistanceCm), Long Range Attachment and Cloth Terminal, ties Asset to it, evaluates it, paints the
// MaxDistance map from the imported sim vertices (PinWeights) and evaluates again. Empty on success, else the reason.
FString BuildDataflow(UDataflow& Graph, UChaosClothAsset& Asset, const UStaticMesh& Mesh, double PinPercent, bool bPinLeft, double MaxDistanceCm, int32& OutPinned);

bool HandleVerifyClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeClothAsset(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleVerifyClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleMakeClothDataflow(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpCloth
