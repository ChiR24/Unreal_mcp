// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// Branching dialogue (Domains/Interaction/Dialogue): nodes (a line a speaker says) with choices, each shown only when
// the flags it requires hold and those it forbids do not, setting and clearing flags, and leading to another node or
// ending the conversation. The model checker (McpModelCheck) plays every choice from the start node, over every value of the flags
// the conversation does not set itself (FreeFlags: whatever the rest of the game may have left them as), and finds:
// nodes no play reaches, dead ends (a node that is not an end where no choice is shown, so the conversation hangs),
// loops no play can leave (the player can only go round), and for each ending whether some play reaches it.
namespace McpDialogueGraph
{
struct FChoice
{
    FString Text;
    TArray<int32> Requires;
    TArray<int32> Forbids;
    TArray<int32> Sets;
    TArray<int32> Clears;
    int32 Next = INDEX_NONE; // INDEX_NONE ends the conversation
};

struct FNode
{
    FString Id;
    FString Speaker;
    FString Line;
    TArray<FChoice> Choices;
    bool bEnd = false; // the conversation may stop here (a node with no choices at all is an end too)
};

struct FProblem
{
    TArray<FString> Flags;
    TArray<FNode> Nodes;
    int32 Start = 0;
    TArray<int32> StartFlags; // hold when the conversation begins
    TArray<int32> FreeFlags;  // may hold or not when it begins
    int32 MaxStates = 1 << 20;
};

struct FStep
{
    int32 Node = 0;
    int32 Choice = INDEX_NONE; // INDEX_NONE for a starting assumption about a free flag
    int32 Flag = INDEX_NONE;   // that flag
};

struct FResult
{
    FString Error;
    bool bExhausted = false;
    int32 States = 0;
    TArray<int32> Unreached;          // nodes no play reaches
    int32 DeadEnds = 0;
    TArray<FStep> DeadEnd;            // the shortest play into a dead end (its last step's node hangs)
    int32 DeadEndNode = INDEX_NONE;
    bool bTrap = false;               // a loop no play can leave
    TArray<FStep> Trap;
    TArray<int32> Endings;            // end nodes (marked end, or with no choice) some play reaches
    TArray<int32> UnreachedEndings;   // end nodes no play reaches
};

FResult Check(const FProblem& Problem);
} // namespace McpDialogueGraph
