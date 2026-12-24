// Copyright (c) 2025 EngineWire Contributors
//
// A kit layout read back from an actor (McpBuilding.h): each instance's mesh and quarter turn found from its transform
// by the transform assemble_modules placed it with, its cell from where that puts the cell's centre.

#include "Domains/Environment/Buildings/McpBuilding.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "GameFramework/Actor.h"

namespace McpBuilding
{
bool PivotCentre(const FString& Pivot, const FVector& Cell, FVector& OutCentre)
{
    const FString Lower = Pivot.ToLower();
    OutCentre = Lower == TEXT("corner") ? Cell / 2.0 : Lower == TEXT("bottom_center") ? FVector(0.0, 0.0, Cell.Z / 2.0) : FVector::ZeroVector;
    return Lower == TEXT("corner") || Lower == TEXT("center") || Lower == TEXT("bottom_center");
}

bool ReadLayout(AActor* Actor, const TSharedPtr<FJsonObject>& Payload, double Deadline, FBuiltLayout& Out, FString& Why, FString& Code)
{
    McpModuleAssembly::FModuleRequest& Request = Out.Request;
    Code = TEXT("INVALID_ARGUMENT");
    Request.Cell = ExtractVectorField(Payload, TEXT("cellSize"), FVector::ZeroVector);
    if (Request.Cell.X <= 0.0 || Request.Cell.Y <= 0.0 || Request.Cell.Z <= 0.0 || !PivotCentre(GetJsonStringField(Payload, TEXT("pivot")), Request.Cell, Request.Centre))
    {
        Why = TEXT("cellSize must be {x, y, z} above 0, in cm, and pivot corner, center or bottom_center: the kit's own");
        return false;
    }
    // Which sides of the grid may face out: the floor by default, as assemble_modules.
    TArray<FString> Open = McpGetStringListField(Payload, TEXT("openSides"), TEXT(""));
    Open = Payload->HasField(TEXT("openSides")) ? Open : TArray<FString>{TEXT("-Z")};
    for (int32 Side = 0; Side < 6; ++Side)
    {
        Request.In.OpenSide[Side] = Open.ContainsByPredicate([Side](const FString& Name) { return Name.ToUpper() == McpModuleKit::SideName(Side); });
    }
    // Every instance, world transform relative to the actor's.
    struct FSeen
    {
        int32 Piece = 0;
        FTransform Relative;
        FString Name;
    };
    TArray<FSeen> Seen;
    const FTransform Root = Actor->GetActorTransform();
    TArray<UStaticMeshComponent*> Parts;
    Actor->GetComponents(Parts);
    for (UStaticMeshComponent* Part : Parts)
    {
        UStaticMesh* Mesh = Part->GetStaticMesh();
        if (!McpHandlerUtils::MeshSource(Mesh))
        {
            continue;
        }
        int32 Piece = Request.Pieces.IndexOfByPredicate([Mesh](const McpModuleAssembly::FModulePiece& Each) { return Each.Mesh == Mesh; });
        Piece = Piece != INDEX_NONE ? Piece : Request.Pieces.Add({Mesh, 1.0});
        UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Part);
        const int32 Count = Instanced ? Instanced->GetInstanceCount() : 1;
        for (int32 Index = 0; Index < Count; ++Index)
        {
            FTransform World = Part->GetComponentTransform();
            if (Instanced)
            {
                Instanced->GetInstanceTransform(Index, World, true);
            }
            Seen.Add({Piece, World.GetRelativeTransform(Root), FString::Printf(TEXT("%s[%d]"), *Part->GetName(), Index)});
        }
    }
    Out.Instances = Seen.Num();
    if (Seen.Num() == 0 || Request.Pieces.Num() > 32)
    {
        Why = Seen.Num() == 0 ? FString(TEXT("the actor has no static mesh with source geometry")) : FString(TEXT("the actor holds more than 32 meshes: no kit is that large"));
        Code = TEXT("NOT_A_KIT");
        return false;
    }
    Request.bTurn = true;
    Request.EmptyWeight = 1.0;
    if (!McpModuleAssembly::BuildVariants(Request, Deadline, Why))
    {
        Code = TEXT("NOT_A_KIT");
        return false;
    }
    // Each instance's turn and cell: T = (move by -Centre, turn by Turns) then move to the cell's centre At.
    TArray<TPair<FIntVector, int32>> Cells;
    FIntVector Low(MAX_int32), High(MIN_int32);
    for (const FSeen& Each : Seen)
    {
        const FRotator Rotation = Each.Relative.Rotator();
        const int32 Turns = ((FMath::RoundToInt(Rotation.Yaw / 90.0) % 4) + 4) % 4;
        const int32 Variant = Request.In.Variants.IndexOfByPredicate([&](const McpModuleKit::FModuleVariant& V) { return V.Module == Each.Piece && V.Turns == Turns; });
        const FVector At = Each.Relative.GetLocation() + FQuat(FVector::UpVector, FMath::DegreesToRadians(90.0 * Turns)).RotateVector(Request.Centre);
        const FVector Grid = At / Request.Cell - FVector(0.5);
        const FIntVector Cell(FMath::RoundToInt(Grid.X), FMath::RoundToInt(Grid.Y), FMath::RoundToInt(Grid.Z));
        const bool bOnGrid = Variant != INDEX_NONE && FMath::Abs(Rotation.Yaw - 90.0 * FMath::RoundToInt(Rotation.Yaw / 90.0)) < 0.5 &&
                             FMath::Abs(Rotation.Pitch) < 0.5 && FMath::Abs(Rotation.Roll) < 0.5 && Each.Relative.GetScale3D().Equals(FVector::OneVector, 0.01) &&
                             (Grid - FVector(Cell)).GetAbsMax() < 0.01;
        if (!bOnGrid)
        {
            Out.OffGrid.Add(Each.Name);
            continue;
        }
        Cells.Emplace(Cell, Variant);
        Low = FIntVector(FMath::Min(Low.X, Cell.X), FMath::Min(Low.Y, Cell.Y), FMath::Min(Low.Z, Cell.Z));
        High = FIntVector(FMath::Max(High.X, Cell.X), FMath::Max(High.Y, Cell.Y), FMath::Max(High.Z, Cell.Z));
    }
    if (Cells.Num() == 0)
    {
        Why = FString::Printf(TEXT("no instance stands on a %s cm grid with this pivot: give the cellSize and pivot the kit was made for"), *Request.Cell.ToCompactString());
        Code = TEXT("NOT_A_KIT");
        return false;
    }
    // The grid spans what stands from the lowest cell to the highest: instances far apart would make a grid of billions.
    // A building is at most 4096 cells with its roof (compile_building), so a read many times that is not one building.
    const FIntVector Span = High - Low + FIntVector(1);
    if (static_cast<int64>(Span.X) * Span.Y * Span.Z > 65536)
    {
        Why = FString::Printf(TEXT("the instances span %d x %d x %d cells, more than one building (at most 65536 cells): read each building's own actor"), Span.X, Span.Y, Span.Z);
        Code = TEXT("NOT_A_KIT");
        return false;
    }
    Out.Origin = Low;
    Request.In.Size = Span;
    const int32 Empty = Request.In.Variants.Num() - 1;
    Out.Placed.Init(Empty, Request.In.Size.X * Request.In.Size.Y * Request.In.Size.Z);
    for (const TPair<FIntVector, int32>& Each : Cells)
    {
        const FIntVector P = Each.Key - Low;
        int32& Slot = Out.Placed[(P.Z * Request.In.Size.Y + P.Y) * Request.In.Size.X + P.X];
        if (Slot != Empty)
        {
            Out.Shared.AddUnique(Each.Key);
        }
        Slot = Each.Value;
    }
    // The ground nothing stands on at any height (an L's missing corner, a court) is outside, not a hole in the building.
    McpModuleKit::MarkEmptyColumns(Request.In, Out.Placed);
    return true;
}
} // namespace McpBuilding
