#pragma once

#include "CoreMinimal.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Foundation/Diagnostics/McpSlowPhase.h"
#include "GameFramework/Actor.h"

// An actor moved from code in the editor world kept its collision queries on the old spot: a trace,
// a foliage drop or a placement check missed it where it now stands, though PIE (a fresh copy) was
// right. The gizmo and the Details panel end every move with PostEditMove (construction scripts,
// navigation, listeners); a move made here ends the same way, and its bodies are rebuilt where it is.
static inline void McpFinishEditorMove(AActor *Actor) {
  UWorld *World = Actor ? Actor->GetWorld() : nullptr;
  if (!World || World->IsGameWorld())
    return;
  const FMcpSlowPhase Timed(TEXT("making ") + Actor->GetActorLabel() + TEXT(" anew after its move (its construction script)"));
  Actor->PostEditMove(true);
  TArray<UPrimitiveComponent *> Primitives;
  Actor->GetComponents(Primitives);
  for (UPrimitiveComponent *Primitive : Primitives) {
    if (Primitive->IsPhysicsStateCreated())
      Primitive->RecreatePhysicsState();
  }
}

// Actor moved by Offset as a fix moves it: recorded for undo, teleported (no sweep), the move ended as above and its
// package marked changed.
static inline void McpMoveActorBy(AActor *Actor, const FVector &Offset) {
  Actor->Modify();
  Actor->SetActorLocation(Actor->GetActorLocation() + Offset, false, nullptr, ETeleportType::TeleportPhysics);
  McpFinishEditorMove(Actor);
  Actor->MarkPackageDirty();
}
