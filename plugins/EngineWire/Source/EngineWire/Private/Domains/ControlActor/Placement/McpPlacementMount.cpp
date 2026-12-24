// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Placement/McpPlacementShapes.h"
#include "Domains/Inspect/World/McpWorldGraph.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"

#include "Components/MeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"

namespace McpPlacement {
namespace {
// A sky dome: every part it draws is drawn as sky (McpDrawsSky), behind everything. Its bounds hold the whole level, so
// it read as the box every actor was inside and every placement overlapped.
bool DrawsOnlySky(const AActor &Actor) {
  TInlineComponentArray<UPrimitiveComponent *> Parts(&Actor);
  int32 Drawn = 0;
  for (const UPrimitiveComponent *Part : Parts) {
    if (!IsDrawnPart(Part)) {
      continue;
    }
    if (!McpInspectHandlers::McpDrawsSky(*Part)) {
      return false;
    }
    ++Drawn;
  }
  return Drawn > 0;
}
} // namespace

bool IsBoundsOnlyActor(const AActor *Actor) {
  if (!Actor) {
    return true;
  }
  if (DrawsOnlySky(*Actor)) {
    return true;
  }
  // The first native class up the chain: a Blueprint's own asset name (BP_Lighthouse) said nothing of what it is.
  const UClass *Class = Actor->GetClass();
  while (Class && !Class->HasAnyClassFlags(CLASS_Native)) {
    Class = Class->GetSuperClass();
  }
  const FString ClassName = Class ? Class->GetName() : FString();
  return ClassName.Contains(TEXT("Volume")) ||
         ClassName.Contains(TEXT("Trigger")) ||
         ClassName.Contains(TEXT("Fog")) ||
         ClassName.Contains(TEXT("Light")) ||
         ClassName.Contains(TEXT("PlayerStart")) ||
         ClassName.Contains(TEXT("WorldSettings")) ||
         ClassName.Contains(TEXT("Brush")) ||
         // Subsystem debug-draw proxies (SmartObject, navigation, mass entity)
         // carry bounds spanning the whole level, so without this every actor
         // reports an overlap against them and the real findings drown.
         ClassName.Contains(TEXT("RenderingActor")) ||
         ClassName.Contains(TEXT("Subsystem")) ||
         // PIE spawns one per player; every teleport in a play session read
         // "intersects GameplayDebuggerCategoryReplicator0 by 64 units".
         ClassName.Contains(TEXT("GameplayDebugger")) ||
         // An editor group (Ctrl+G) draws nothing and its bounds are its members': a new group read "nothing below it".
         ClassName == TEXT("GroupActor") ||
         // A World Partition HLOD stands in, far off, for actors already counted; it is no thing of its own.
         ClassName.Contains(TEXT("HLOD"));
}

bool IsDrawnPart(const UPrimitiveComponent *Part) {
  return Part && Part->IsRegistered() && Part->IsVisible() && !Part->bHiddenInGame && !Part->IsEditorOnly();
}

bool DrawsNothing(const UPrimitiveComponent &Part, const FVector &At) {
  AActor *Owner = Part.GetOwner();
  if (!Owner) {
    return !IsDrawnPart(&Part); // the level's own brushes belong to no actor
  }
  TArray<AActor *> Those;
  Owner->GetAttachedActors(Those);
  Those.Add(Owner);
  return !Those.ContainsByPredicate([&At](const AActor *Actor) {
    TInlineComponentArray<UPrimitiveComponent *> Parts(Actor);
    return !Actor->IsHidden() && Parts.ContainsByPredicate([&At](const UPrimitiveComponent *Each) {
      // A mesh component with no mesh has no size, and draws nothing.
      return IsDrawnPart(Each) && Each->Bounds.SphereRadius > 0.0 && Each->Bounds.GetBox().ExpandBy(50.0).IsInsideOrOn(At);
    });
  });
}

bool IsStandingPart(const UPrimitiveComponent *Part) {
  const APawn *Pawn = Part ? Cast<APawn>(Part->GetOwner()) : nullptr;
  return IsDrawnPart(Part) || (Pawn && Pawn->GetRootComponent() == Part);
}

FBox StandingBounds(const AActor &Actor) {
  FBox Solid(ForceInit), Drawn(ForceInit);
  bool bCollides = false;
  TInlineComponentArray<UPrimitiveComponent *> Parts(&Actor);
  for (const UPrimitiveComponent *Part : Parts) {
    const bool bSolid = Part->IsRegistered() && Part->IsCollisionEnabled();
    bCollides |= bSolid;
    if (bSolid && IsStandingPart(Part)) {
      Solid += Part->Bounds.GetBox();
    } else if (IsDrawnPart(Part) && Part->IsA<UMeshComponent>()) {
      Drawn += Part->Bounds.GetBox();
    }
  }
  return Solid.IsValid || !bCollides ? Solid : Drawn;
}

FBox DrawnBounds(const AActor &Actor) {
  FBox Box(ForceInit);
  TInlineComponentArray<UPrimitiveComponent *> Parts(&Actor);
  for (const UPrimitiveComponent *Part : Parts) {
    if (IsDrawnPart(Part)) {
      Box += Part->Bounds.GetBox();
    }
  }
  return Box.IsValid ? Box : Actor.GetComponentsBoundingBox(true);
}

FBox DrawnBoundsIn(const AActor &Actor, const FTransform &Frame) {
  FBox Box(ForceInit);
  TInlineComponentArray<UPrimitiveComponent *> Parts(&Actor);
  for (const UPrimitiveComponent *Part : Parts) {
    if (IsDrawnPart(Part)) {
      Box += Part->CalcBounds(Part->GetComponentTransform().GetRelativeTransform(Frame)).GetBox();
    }
  }
  return Box;
}

bool HangsOn(const FBox &ActorBox, const FBox &OtherBox, const double Touch) {
  const FBox Shared = ActorBox.ExpandBy(Touch).Overlap(OtherBox);
  if (OtherBox.GetExtent().GetMin() <= 1.0 || !Shared.IsValid) {
    return false;
  }
  const FVector Own = ActorBox.GetSize();
  const FVector Size = Shared.GetSize();
  const bool bAcrossX = Size.X <= Size.Y;
  const double Depth = bAcrossX ? Size.X : Size.Y;
  return Depth < Size.Z && Depth <= FMath::Max(2.0 * Touch, 0.25 * (bAcrossX ? Own.X : Own.Y));
}

AActor *FindMount(UWorld *World, AActor *Actor, const FBox &ActorBox, const double Touch) {
  McpWorldGraph::FGraph &Graph = McpWorldGraph::FGraph::Current(World);
  for (const int32 Index : Graph.Within(ActorBox.ExpandBy(Touch + 1.0), [](const McpWorldGraph::FObject &) { return true; })) {
    AActor *Other = Graph.Objects[Index].Actor.Get();
    if (!Other || Other == Actor || Other->IsHidden() || IsBoundsOnlyActor(Other)) {
      continue;
    }
    if (HangsOn(ActorBox, StandingBounds(*Other), Touch)) {
      return Other;
    }
  }
  return nullptr;
}

AActor *FindBodilessSupport(UWorld *World, AActor *Actor, const FBox &ActorBox, const double Touch) {
  McpWorldGraph::FGraph &Graph = McpWorldGraph::FGraph::Current(World);
  for (const int32 Index : Graph.Within(ActorBox.ExpandBy(Touch + 1.0), [](const McpWorldGraph::FObject &) { return true; })) {
    AActor *Other = Graph.Objects[Index].Actor.Get();
    if (!Other || Other == Actor || Other->IsHidden() || IsBoundsOnlyActor(Other)) {
      continue;
    }
    const FBox Box = DrawnBounds(*Other);
    const bool bUnder = Box.IsValid && FMath::Abs(Box.Max.Z - ActorBox.Min.Z) <= Touch && Box.Min.X < ActorBox.Max.X &&
                        Box.Max.X > ActorBox.Min.X && Box.Min.Y < ActorBox.Max.Y && Box.Max.Y > ActorBox.Min.Y;
    // A mesh made with no collision has no body: no trace strikes it, as none strikes one with collision off.
    bool bSolid = false;
    TInlineComponentArray<UPrimitiveComponent *> Parts(Other);
    for (const UPrimitiveComponent *Part : Parts) {
      bSolid |= McpIsSolidBody(Part);
    }
    if (bUnder && !bSolid) {
      return Other;
    }
  }
  return nullptr;
}
} // namespace McpPlacement
