// Copyright (c) 2025 EngineWire Contributors
// The editor's own rule for hanging one actor on another (UEditorEngine::CanParentActors): both stand in one level.
// Across levels each level holds a reference into the other (the attachment and its owner), and neither can be saved
// any more. Actors of a running game may hang on any.
#pragma once

#include "CoreMinimal.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"

// True when an actor of ChildLevel may hang on Parent. Otherwise false, with OutWhy naming both levels and saying what
// to do: Fix, such as moving one actor into the other's level.
inline bool McpCanHangInLevel(const ULevel *ChildLevel, const FString &ChildName, const AActor &Parent, const TCHAR *Fix,
                              FString &OutWhy) {
  const ULevel *ParentLevel = Parent.GetLevel();
  const UWorld *World = ParentLevel ? ParentLevel->GetWorld() : nullptr;
  if (!ChildLevel || !ParentLevel || ChildLevel == ParentLevel || (World && World->IsGameWorld())) {
    return true;
  }
  OutWhy = FString::Printf(TEXT("%s is in %s and %s in %s: an actor hangs only on one in its own level (across levels "
                                "neither level could be saved again). %s"),
                           *ChildName, *ChildLevel->GetOutermost()->GetName(), *Parent.GetActorLabel(),
                           *ParentLevel->GetOutermost()->GetName(), Fix);
  return false;
}
