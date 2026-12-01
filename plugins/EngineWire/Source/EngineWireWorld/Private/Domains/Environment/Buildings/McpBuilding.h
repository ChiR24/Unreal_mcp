// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Environment/Modules/McpModuleKit.h"

class AActor;
class UStaticMesh;
class UWorld;

// Buildings and city blocks from a modular kit (T063). audit_building reads a kit layout back from an actor's instances
// and judges it: pieces off the grid or sharing a cell, faces that meet a neighbour they do not match (socket
// mismatches) or an empty cell (gaps), faces drawn on one plane (Z-fighting), and whether a pawn can walk from an
// entrance to each place asked. compile_building solves a footprint and floor count as assemble_modules does, with each
// piece limited to the floors and the edge or inside cells asked of it, and audits what it spawned; compile_city_block
// splits a block into lots and compiles a building on each.
namespace McpBuilding
{
// A layout read back from an actor (McpBuildingRead.cpp).
struct FBuiltLayout
{
    McpModuleAssembly::FModuleRequest Request;  // the actor's meshes as pieces, their faces read, the grid it spans
    TArray<int32> Placed;                       // a variant per cell; the last variant is the empty cell
    FIntVector Origin = FIntVector::ZeroValue;  // the grid's first cell, in cells from the actor's origin
    TArray<FString> OffGrid;                    // instances not on a cell, or not turned by quarter turns
    TArray<FIntVector> Shared;                  // cells two instances stand in
    int32 Instances = 0;
};

/** The pivot's cell centre in a piece's own space (corner, center or bottom_center); false for another word. */
bool PivotCentre(const FString& Pivot, const FVector& Cell, FVector& OutCentre);
/** Actor's instanced and plain static meshes as a kit layout on cellSize; false with why and a code. */
bool ReadLayout(AActor* Actor, const TSharedPtr<FJsonObject>& Payload, double Deadline, FBuiltLayout& Out, FString& OutWhy, FString& OutCode);
/** audit_building's judgement of Actor (McpBuildingAudit.cpp): verdict pass, fail or inconclusive with every finding. */
TSharedPtr<FJsonObject> Audit(UWorld* World, AActor* Actor, const FBuiltLayout& Layout, const TSharedPtr<FJsonObject>& Payload);

// A lot of a city block: a rectangle (centre, half sizes, yaw) cut from the block by recursive splits.
struct FLot
{
    FVector2D Centre = FVector2D::ZeroVector;
    FVector2D Half = FVector2D::ZeroVector;  // along its own X (its frontage) and Y
    double Yaw = 0.0;                         // radians
};

/** The block (a rectangle) split across its longer side until every lot is at most MaxArea and at least MinSide a side,
    at a random point between 35% and 65% (Parish and Mueller 2001s lot subdivision); the block is first kept Street in
    from every side. */
TArray<FLot> SplitLots(const FLot& Block, double MaxArea, double MinSide, double Street, int32 Seed);

// Where each piece of a building's kit may stand: its floors (0 the ground floor; the roof layers are floors and up) and
// on the footprint's edge, inside it, or either.
struct FPieceRule
{
    int32 Lowest = 0;
    int32 Highest = MAX_int32;   // MAX_int32: the top storey (floors - 1); roof pieces name the roof layers
    int32 Place = 0;             // 0 any, 1 edge, 2 inside
};

/** The kit of a building call (assemble_modules' modules, cellSize, pivot, rotations, seed, emptyWeight, openSides, each
    module's floors and place), its faces read before Deadline; false with why and a code. */
bool ReadKit(const TSharedPtr<FJsonObject>& Payload, McpModuleAssembly::FModuleRequest& Out, TArray<FPieceRule>& OutRules, double Deadline, FString& OutWhy, FString& OutCode);
/** The grid of a footprint (Mask, X fastest, 1 inside) of Floors storeys and Roof layers over it: every storey cell in the
    footprint holds a piece its rule allows, a roof cell a roof piece or nothing, and nothing stands outside it. */
void Constrain(McpModuleAssembly::FModuleRequest& Request, const TArray<FPieceRule>& Rules, const FIntPoint& Size, const TArray<uint8>& Mask, int32 Floors, int32 Roof);

// compile_building's solid (McpBuildingSolid.cpp): the kit's pieces united by Manifold into one watertight shell.
struct FKitSolid
{
    bool bOk = false;
    bool bUnavailable = false;
    bool bManifold = false;
    bool bHolds = false;         // a closed manifold, crossing itself nowhere, its pieces sharing no volume
    int32 Pieces = 0;
    int32 Repaired = 0;          // pieces the exact repair closed first
    int32 Genus = 0;
    int32 Shells = 0;
    int32 Triangles = 0;
    double Volume = 0.0;         // cm3, of the union
    double PieceVolume = 0.0;    // cm3, the pieces' own summed
    double Overlap = 0.0;        // cm3 the pieces share
    FVector Pivot = FVector::ZeroVector;
    UStaticMesh* Mesh = nullptr; // the written shell
    FString Asset;
    FString Why;
};

/** The layout's pieces at Where united and measured; with bWrite, a shell that holds is written at AssetPath. */
FKitSolid MergeKit(const McpModuleAssembly::FModuleRequest& Request, const TArray<int32>& Placed, const FTransform& Where, const FString& AssetPath, bool bWrite);
/** The written shell as a static mesh actor labelled Name; null when it cannot be spawned. */
AActor* SpawnShell(UWorld* World, const FKitSolid& Solid, const FString& Name);
TSharedPtr<FJsonObject> KitSolidJson(const FKitSolid& Solid);

bool HandleAuditBuilding(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileBuilding(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileCityBlock(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpBuilding
