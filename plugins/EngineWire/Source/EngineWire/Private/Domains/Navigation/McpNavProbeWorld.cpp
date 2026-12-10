// Copyright (c) 2025 EngineWire Contributors
// Probe worlds (McpNavProbeWorld.h), kept from probe to probe so that a probe never waits for the renderer.
// - No render or physics scene: a probe is walked on its nav mesh alone, gathered from its pieces' collision, never
//   drawn or simulated. With a scene, each piece registered render state and the teardown flushed the renderer.
// - Kept: a world's teardown deinitialises its world subsystems, and one the level's worlds get (Color Correct Regions)
//   flushes the renderer as it goes; and a new world hands its empty BSP model's buffers to the renderer, its components'
//   first update waiting until the renderer has taken them, which is when it has drawn the frame in hand (seconds a
//   frame on a software renderer). So a probe's world is emptied when the probe ends, of what a teardown takes with it
//   (the probe's actors, then its navigation system), and the next probe has it; another is made only while every kept
//   one is in use. They are torn down as the engine exits.
// - An editor world, as the level is: navigation keeps what it builds from in a world subsystem made for game and editor
//   worlds only. Each has a world context of its own for as long as it is kept: a map load counts an editor world without
//   one as leaked (fatal by default). The level is the first editor world context, made as the editor starts.
// - Never in an undo step, and in the engine's transient package, as the editor's preview worlds are: a map load unloads
//   every other package holding a world (which tears its world down), and the editor's unsaved-assets tracker walks
//   every non-transient world package (on 5.3 it asserted on a probe's level once its world was gone).
// - The first is made by the first probe, which so waits one frame for its model's buffers; no later probe waits.
#include "Domains/Navigation/McpNavProbeWorld.h"

#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ITransaction.h"
#include "UObject/Package.h"

namespace McpNavProbe {
namespace {
UWorld::InitializationValues Values() {
  return UWorld::InitializationValues().InitializeScenes(false).SetTransactional(false);
}

struct FKept {
  UWorld *World = nullptr;
  TArray<const AActor *> Own; // what the world was made with (its settings and default brush), kept when emptied
};
TArray<FKept> GKept;    // every world made, rooted, each in its world context
TArray<UWorld *> GFree; // the kept worlds no probe has

void TearDownAll() {
  for (const FKept &Kept : GKept) {
    Kept.World->DestroyWorld(false);
    if (GEngine) {
      GEngine->DestroyWorldContext(Kept.World);
    }
    Kept.World->RemoveFromRoot();
    Kept.World->MarkAsGarbage();
  }
  GKept.Reset();
  GFree.Reset();
}

UWorld *Make() {
  const FName Name = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("McpNavProbe"));
  const UWorld::InitializationValues IVS = Values();
  UWorld *World = UWorld::CreateWorld(EWorldType::Editor, false, Name, GetTransientPackage(), true, ERHIFeatureLevel::Num, &IVS);
  if (!World) {
    return nullptr;
  }
  GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World);
  if (GKept.IsEmpty()) {
    FCoreDelegates::OnEnginePreExit.AddStatic(&TearDownAll);
  }
  FKept &Kept = GKept.AddDefaulted_GetRef();
  Kept.World = World;
  for (const AActor *Actor : World->PersistentLevel->Actors) {
    Kept.Own.Add(Actor);
  }
  return World;
}
} // namespace

UWorld *OpenWorld() {
  check(IsInGameThread());
  if (!GEngine) {
    return nullptr;
  }
  return GFree.Num() ? GFree.Pop() : Make();
}

void CloseWorld(UWorld *World) {
  check(IsInGameThread());
  const FKept *Kept = World ? GKept.FindByPredicate([World](const FKept &One) { return One.World == World; }) : nullptr;
  if (!Kept || GFree.Contains(World)) {
    return;
  }
  // The actors first, while the navigation system is there to let go of what they added to it; none in an undo step.
  {
    TGuardValue<ITransaction *> NoUndo(GUndo, nullptr);
    TArray<AActor *> Made;
    for (AActor *Actor : World->PersistentLevel->Actors) {
      if (IsValid(Actor) && !Kept->Own.Contains(Actor)) {
        Made.Add(Actor);
      }
    }
    for (AActor *Actor : Made) {
      if (IsValid(Actor)) {
        World->DestroyActor(Actor, false, false);
      }
    }
  }
  // A destroyed actor leaves an empty slot in its level's list, searched at each destroy.
  World->PersistentLevel->SortActorList();
  World->SetNavigationSystem(nullptr);
  GFree.Add(World);
}
} // namespace McpNavProbe
