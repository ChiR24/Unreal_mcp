// Copyright (c) 2025 EngineWire Contributors
//
// generate_dungeon's builder (McpDungeon.h): the layout as level actors.

#include "Domains/LevelStructure/Dungeon/McpDungeon.h"
#include "Domains/ControlActor/Placement/Room/McpWalkFix.h"

#include "Components/StaticMeshComponent.h"
#include "Editor/EditorEngine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TargetPoint.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "ScopedTransaction.h"

namespace McpDungeon
{
namespace
{
struct FSpawner
{
    UWorld* World;
    const FBuild& Where;
    FName Folder;
    UStaticMesh* Cube;
    TArray<TSharedPtr<FJsonValue>> Actors;
    int32 Count = 0;

    AActor* Place(UClass* Class, const FString& Role, const FVector& At, const FVector& Scale, const FString& Tag,
                  const FRotator& Turn = FRotator::ZeroRotator)
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        AActor* Actor = World->SpawnActor(Class ? Class : AStaticMeshActor::StaticClass(), &At, &Turn, Params);
        if (!Actor)
        {
            return nullptr;
        }
        if (AStaticMeshActor* Mesh = Class ? nullptr : Cast<AStaticMeshActor>(Actor))
        {
            Mesh->GetStaticMeshComponent()->SetStaticMesh(Cube);
            Mesh->GetStaticMeshComponent()->SetMaterial(0, Where.Material);
        }
        Actor->SetActorScale3D(Scale);
        // Unique in the level, so the in-level proof, which finds actors by label, finds these and no other.
        FActorLabelUtilities::SetActorLabelUnique(Actor, FString::Printf(TEXT("%s_%s"), *Where.Name, *Role));
        Actor->SetFolderPath(Folder);
        Actor->Tags.Add(FName(*(TEXT("mcp.dungeon:") + Where.Name)));
        if (!Tag.IsEmpty())
        {
            Actor->Tags.Add(FName(*Tag));
        }
        if (Role.StartsWith(TEXT("Wall")))
        {
            McpPlacement::DeclareAccess(*Actor, McpPlacement::EAccess::Wall); // a wall of its rooms, whatever its block shape
        }
        ++Count;
        if (!Role.StartsWith(TEXT("Floor")) && !Role.StartsWith(TEXT("Wall")))
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("role"), Role);
            Row->SetStringField(TEXT("actor"), Actor->GetActorLabel());
            Actors.Add(MakeShared<FJsonValueObject>(Row));
        }
        return Actor;
    }

    // A pickup the player walks through: it neither blocks nor cuts the nav mesh under it.
    static void WalkThrough(AActor* Actor)
    {
        if (AStaticMeshActor* Mesh = Cast<AStaticMeshActor>(Actor))
        {
            Mesh->GetStaticMeshComponent()->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
            Mesh->GetStaticMeshComponent()->SetCanEverAffectNavigation(false);
        }
    }
};
} // namespace

TSharedPtr<FJsonObject> Build(UWorld* World, const FLayout& Layout, const FSpec& Spec, const FBuild& Where, FString& OutStart,
                              FString& OutGoal, TArray<FString>& OutKeys, TArray<FString>& OutDoors, int32& OutSpawned)
{
    const FScopedTransaction Transaction(FText::FromString(TEXT("Generate dungeon ") + Where.Name));
    FSpawner Spawn{World, Where, FName(*(TEXT("Dungeons/") + Where.Name)), LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
    const double C = Where.CellSize;
    const auto At = [&](const FIntPoint& Cell, double Z) { return Where.Origin + FVector((Cell.X - 1) * C, (Cell.Y - 1) * C, Z); };
    // One slab under the whole grid (its top at the origin's height), and each row's walls as runs standing on it: a
    // wall goes wherever a cell that is not floor touches floor, diagonals included, so no corner is left open. A wall
    // rests on the slab rather than sinking into it, so no face of one lies in a face of the other (which flickers).
    const FVector Middle((Spec.Width - 1) * 0.5 * C, (Spec.Height - 1) * 0.5 * C, -10.0);
    Spawn.Place(nullptr, TEXT("Floor"), Where.Origin + Middle, FVector(Spec.Width * C / 100.0, Spec.Height * C / 100.0, 0.2), FString());
    const auto Walled = [&Layout](int32 X, int32 Y)
    {
        bool bBesideFloor = false;
        for (int32 DX = -1; DX <= 1; ++DX)
            for (int32 DY = -1; DY <= 1; ++DY) bBesideFloor |= Layout.Floor.Contains(FIntPoint(X + DX, Y + DY));
        return !Layout.Floor.Contains(FIntPoint(X, Y)) && bBesideFloor;
    };
    for (int32 Y = 1; Y <= Spec.Height; ++Y)
    {
        for (int32 X = 1; X <= Spec.Width; ++X)
        {
            if (!Walled(X, Y)) continue;
            int32 Last = X;
            while (Last < Spec.Width && Walled(Last + 1, Y)) ++Last;
            const FVector Center = (At(FIntPoint(X, Y), 0.0) + At(FIntPoint(Last, Y), 0.0)) * 0.5 + FVector(0, 0, Where.WallHeight * 0.5);
            Spawn.Place(nullptr, FString::Printf(TEXT("Wall_%d-%d_%d"), X, Last, Y), Center,
                        FVector((Last - X + 1) * C / 100.0, C / 100.0, Where.WallHeight / 100.0), FString());
            X = Last;
        }
    }
    for (int32 Index = 0; Index < Layout.Doors.Num(); ++Index)
    {
        // Across the passage: the cube's thin side faces the two walls of its chokepoint; a door class spans its local Y,
        // so it is turned a quarter where the passage runs along Y (walls on either side in X).
        const FIntPoint Cell = Layout.Doors[Index];
        const bool bWallsOnX = !Layout.Floor.Contains(Cell + FIntPoint(1, 0)) && !Layout.Floor.Contains(Cell + FIntPoint(-1, 0));
        const FVector Scale = Where.DoorClass ? FVector(1.0) : bWallsOnX ? FVector(C / 100.0, 0.2, Where.WallHeight / 100.0)
                                                                          : FVector(0.2, C / 100.0, Where.WallHeight / 100.0);
        const FRotator Turn(0.0, Where.DoorClass && bWallsOnX ? 90.0 : 0.0, 0.0);
        if (const AActor* Door = Spawn.Place(Where.DoorClass, FString::Printf(TEXT("Door%d"), Index + 1),
                                             At(Cell, Where.DoorClass ? 0.0 : Where.WallHeight * 0.5), Scale,
                                             FString::Printf(TEXT("mcp.lock:key%d"), Index + 1), Turn))
        {
            OutDoors.Add(Door->GetActorLabel());
        }
    }
    for (int32 Index = 0; Index < Layout.Keys.Num(); ++Index)
    {
        AActor* Key = Spawn.Place(Where.KeyClass, FString::Printf(TEXT("Key%d"), Index + 1), At(Layout.Keys[Index], 50.0),
                                  Where.KeyClass ? FVector(1.0) : FVector(0.3), FString::Printf(TEXT("mcp.key:key%d"), Index + 1));
        FSpawner::WalkThrough(Key);
        if (Key)
        {
            OutKeys.Add(Key->GetActorLabel());
        }
    }
    for (int32 Index = 0; Index < Layout.Treasures.Num(); ++Index)
    {
        FSpawner::WalkThrough(Spawn.Place(nullptr, FString::Printf(TEXT("Treasure%d"), Index + 1), At(Layout.Treasures[Index], 40.0),
                                          FVector(0.25), TEXT("mcp.treasure")));
    }
    const AActor* Start = Spawn.Place(ATargetPoint::StaticClass(), TEXT("Start"), At(Layout.Start, 50.0), FVector(1.0), FString());
    const AActor* Goal = Spawn.Place(ATargetPoint::StaticClass(), TEXT("Goal"), At(Layout.Goal, 50.0), FVector(1.0), TEXT("mcp.goal"));
    OutStart = Start ? Start->GetActorLabel() : FString();
    OutGoal = Goal ? Goal->GetActorLabel() : FString();
    OutSpawned = Spawn.Count;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetArrayField(TEXT("actors"), Spawn.Actors);
    Out->SetStringField(TEXT("folder"), Spawn.Folder.ToString());
    Out->SetStringField(TEXT("tag"), TEXT("mcp.dungeon:") + Where.Name);
    return Out;
}
} // namespace McpDungeon
