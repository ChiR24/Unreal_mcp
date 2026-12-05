// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// manage_ai verify_state_tree (T002): a State Tree's states and transitions as a finite system, searched with
// McpModelCheck. No engine types here; McpStateTreeVerify.cpp reads an asset's editor data into an FProblem.
//
// The semantics follow the 5.x execution context. A system state is the active path (root to leaf, linked subtrees
// opening a frame), or a stop. What the search cannot know is taken both ways: an enter or transition condition may
// pass or fail, an event or delegate may or may not arrive, a path with tasks may succeed or fail (a path with none
// succeeds at once), a delayed transition may fire. What it can know is kept: selection tries children in order and an
// always-selectable child hides the ones after it; tick, event and delegate transitions go before completion, leaf to
// root, the first of highest priority winning; completion transitions go leaf to root in order, the first that
// passes and selects winning, and none sends the tree back to its root; a target that cannot be selected is skipped.
namespace McpStateTreeGraph
{
enum class ESelect : uint8
{
    None,              // cannot be selected
    Enter,             // selected itself, children or not
    InOrder,           // first child that selects
    AnyChild,          // random or highest utility: any child, failing only when every child can fail
    PickOne,           // random weighted by utility: one child, failing when that child does
    FollowTransitions, // its tick, event and delegate transitions' targets
};

// Triggers as EStateTreeTransitionTrigger's bits.
constexpr uint8 TriggerSucceeded = 0x1;
constexpr uint8 TriggerFailed = 0x2;
constexpr uint8 TriggerTick = 0x4;
constexpr uint8 TriggerEvent = 0x8;
constexpr uint8 TriggerDelegate = 0x10;

enum class ETarget : uint8
{
    None,
    Succeeded,            // stop the tree, or complete the linked state this frame runs under
    Failed,
    State,                // FTransition::State
    Parent,               // the owner's parent
    Next,                 // the owner's next sibling
    NextSelectable,       // the first of the owner's later siblings that selects
    NextParent,           // the parent's next sibling
    NextSelectableParent, // the first of the parent's later siblings that selects
};

struct FTransition
{
    uint8 Trigger = TriggerSucceeded | TriggerFailed;
    ETarget Target = ETarget::State;
    int32 State = INDEX_NONE;
    int32 Priority = 1;        // EStateTreeTransitionPriority: higher wins
    bool bConditional = false; // has conditions
    bool bDelayed = false;
    bool bEnabled = true;
};

struct FNode
{
    FString Name;
    int32 Parent = INDEX_NONE;
    TArray<int32> Children;
    ESelect Select = ESelect::InOrder;
    bool bTasks = false;       // has an enabled task
    bool bConditional = false; // enter conditions or a required event
    bool bCheckOnChildTarget = true; // its conditions are tested when a transition targets a state under it
    bool bEnabled = true;
    int32 Link = INDEX_NONE;   // a linked state: the subtree it runs
    bool bExternal = false;    // a linked asset: runs another tree, which may succeed or fail
    bool bSubtree = false;     // a Subtree state: entered only through a link to it, never by its parent's selection
    TArray<FTransition> Transitions;
};

struct FProblem
{
    TArray<FNode> Nodes;
    int32 Root = 0; // the first subtree's root, where the tree starts
    int32 MaxStates = 1 << 20;
};

struct FTransitionRef
{
    int32 Node = INDEX_NONE;
    int32 Index = INDEX_NONE;
};

struct FResult
{
    FString Error;
    bool bExhausted = false;
    int32 States = 0;
    TArray<int32> Unreached;           // enabled states no play makes active
    TArray<FTransitionRef> Dead;       // enabled transitions no play takes
    bool bFinishes = false;            // some play stops the tree by a Succeeded or Failed transition
    TArray<FString> FinishPlay;
    bool bSelectionStop = false;       // some play stops the tree because nothing could be selected from the root
    TArray<FString> SelectionStopPlay;
    bool bSink = false;                // some play leads where the tree can never go back to its start nor stop
    TArray<FString> SinkPlay;
    TArray<int32> SinkStates;          // the active path when it gets there
    bool bTooDeep = false;             // linked states nest past 64 levels (a link loop): those selections fail
};

FResult Check(const FProblem& Problem);
} // namespace McpStateTreeGraph
