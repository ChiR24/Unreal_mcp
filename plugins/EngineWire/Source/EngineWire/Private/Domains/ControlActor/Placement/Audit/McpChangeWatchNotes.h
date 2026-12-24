// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class AActor;

// What a request touched in the editor level, noted while its brackets are open (McpChangeWatchNotes.cpp) and judged when
// it replies (McpChangeWatch.cpp).
namespace McpChangeWatch
{
/** An actor as the request first touched it: where its parts stand and what they draw. */
struct FWatchBefore
{
    bool bNew = false;
    uint32 Where = 0, Drawn = 0;
    FVector4 Stood;
    FString Path; // finds it when a compile of its Blueprint has made it anew
};

struct FWatchNotes
{
    TMap<TWeakObjectPtr<AActor>, FWatchBefore> Touched;
    // A step's reply tells how it stands: told in the open brackets (0), or as it stood when they closed (its Where).
    TMap<TObjectKey<AActor>, uint32> Reported;
    // Every placed copy of a Blueprint the request edits, by path: the compile that follows replaces each copy with a new
    // object of the same name, so a part moved in the Blueprint moved in every copy with no actor of the level modified.
    TMap<FString, FWatchBefore> Copies;
};

/** The notes of RequestId, those of its earlier brackets included; null when no bracket is open for it. */
const FWatchNotes* NotesOf(const FString& RequestId);
} // namespace McpChangeWatch
