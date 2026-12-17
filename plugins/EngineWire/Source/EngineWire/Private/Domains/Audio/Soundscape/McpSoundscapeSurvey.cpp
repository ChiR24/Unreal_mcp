// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Soundscape/McpSoundscapeShared.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "NavigationSystem.h"
#include "Sound/AudioVolume.h"

namespace McpSoundscape
{
namespace
{
bool Matches(const AActor& Actor, const FString& Word)
{
    if (Actor.GetActorLabel().Contains(Word) || Actor.GetName().Contains(Word) || Actor.GetClass()->GetName().Contains(Word))
    {
        return true;
    }
    for (const FName& Tag : Actor.Tags)
    {
        if (Tag.ToString().Contains(Word))
        {
            return true;
        }
    }
    return false;
}

// An emitter a soundscape or sweetener compile placed (McpSoundscapeEmit, McpSweetenerPlace): never an anchor, so a
// recompile does not stand its emitters on the ones it is about to replace, nor one layer on another's.
bool Placed(const AActor& Actor)
{
    return Actor.Tags.ContainsByPredicate([](const FName& Tag)
    {
        const FString Name = Tag.ToString();
        return Name.StartsWith(TEXT("EngineWireSoundscape")) || Name.StartsWith(TEXT("EngineWireSweeteners:"));
    });
}
} // namespace

bool Survey(UWorld* World, const FOptions& Options, FSite& Out, FString& OutError, FString& OutCode)
{
    McpAcousticTrace::FTrace Trace;
    if (!McpAcousticAnalysis::Scan(World, Options.Region, Out.Air, Trace, OutError, OutCode))
    {
        return false;
    }
    const McpAcousticRooms::FGrid& Grid = Out.Air.Grid;
    Out.Air.Segmentation = McpAcousticRooms::Segment(Grid, Options.Region.MergeRatio, Options.Region.MinRoomM3);
    Out.OpenRooms = OpenRooms(Grid, Out.Air.Segmentation);
    const int32 Step = FMath::Max(1, FMath::RoundToInt(Options.ListenerSpacingCm / Grid.Cell));
    TArray<int32> Cells;
    const TArray<FVector> Points = Standing(Grid, Options.ListenerHeightCm, Step, &Cells);
    // Where the level's navmesh reaches the region, listeners stand only where players can; where it does not (no
    // navmesh, or one built elsewhere), on every floor.
    UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    TArray<bool> OnNav;
    OnNav.Init(false, Points.Num());
    int32 Reached = 0;
    if (Nav && Nav->GetDefaultNavDataInstance(FNavigationSystem::DontCreate))
    {
        // The navmesh over this floor: within a cell of the voxel floor's top (the floor itself lies in the solid cell
        // under the feet), never one under or over it.
        const double Within = FMath::Max(Grid.Cell, 30.0);
        for (int32 I = 0; I < Points.Num(); ++I)
        {
            FNavLocation Projected;
            const FVector Feet = Points[I] - FVector(0.0, 0.0, Options.ListenerHeightCm);
            OnNav[I] = Nav->ProjectPointToNavigation(Feet, Projected, FVector(Grid.Cell, Grid.Cell, Within)) && FMath::Abs(Projected.Location.Z - Feet.Z) <= Within;
            Reached += OnNav[I] ? 1 : 0;
        }
    }
    Out.bNavmesh = Reached > 0;
    for (int32 I = 0; I < Points.Num(); ++I)
    {
        if (Out.bNavmesh && !OnNav[I])
        {
            continue;
        }
        FListener Listener;
        Listener.At = Points[I];
        Classify(Out, Cells[I], Listener);
        Out.Listeners.Add(Listener);
    }
    if (Out.Listeners.Num() == 0)
    {
        OutError = TEXT("No listener stands in the region: it has no floor with headroom for the listener height.");
        OutCode = TEXT("NO_LISTENERS");
        return false;
    }
    if (Out.Listeners.Num() > 20000) // mcp-cap: input the call is refused; nothing is cut
    {
        OutError = FString::Printf(TEXT("%d listeners: give a larger listenerSpacing."), Out.Listeners.Num());
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    const FBox Region = FBox(FVector(0.0), FVector(Grid.Size) * Grid.Cell).TransformBy(Grid.Frame);
    Out.InZone.SetNum(Options.Layers.Num());
    Out.Anchors.SetNum(Options.Layers.Num());
    Out.AnchorBoxes.SetNum(Options.Layers.Num());
    Out.Near.SetNum(Options.Layers.Num());
    for (int32 L = 0; L < Options.Layers.Num(); ++L)
    {
        const FLayer& Layer = Options.Layers[L];
        if (!Layer.AnchorMatch.IsEmpty())
        {
            for (TActorIterator<AActor> It(World); It; ++It)
            {
                if (It->IsA<AAudioVolume>() || Placed(**It) || !Matches(**It, Layer.AnchorMatch))
                {
                    continue;
                }
                const FBox Box = It->GetComponentsBoundingBox(true);
                if (Box.IsValid && Box.Intersect(Region))
                {
                    Out.AnchorBoxes[L].Add(Box);
                    Out.Anchors[L].Add(Box.GetCenter());
                }
            }
            if (Out.Anchors[L].Num() == 0)
            {
                OutError = FString::Printf(TEXT("Layer %s: no actor in the region matches anchors \"%s\"."), *Layer.Name, *Layer.AnchorMatch);
                OutCode = TEXT("NO_ANCHORS");
                return false;
            }
        }
        if (Layer.Zone == EZone::Near && !NearField(Grid, Out.AnchorBoxes[L], Layer.NearCm, Out.Near[L], OutError))
        {
            OutError = FString::Printf(TEXT("Layer %s: %s"), *Layer.Name, *OutError);
            OutCode = TEXT("INVALID_ARGUMENT");
            return false;
        }
        Out.InZone[L].SetNum(Out.Listeners.Num());
        for (int32 S = 0; S < Out.Listeners.Num(); ++S)
        {
            Out.InZone[L][S] = InZone(Layer, Out.Listeners[S], Out.Near[L]);
        }
    }
    return true;
}
} // namespace McpSoundscape
