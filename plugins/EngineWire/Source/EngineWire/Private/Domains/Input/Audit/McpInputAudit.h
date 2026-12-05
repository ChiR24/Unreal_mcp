// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"

// manage_networking audit_input (T061): a key-conflict sweep over Enhanced Input mapping contexts, without engine types
// (McpInputAuditHandler.cpp reads the assets). What it knows of the runtime: within a context, one key mapped to two
// actions fires both, which is a clash unless a chord (UInputTriggerChordAction) or different triggers (tap and hold)
// separate them; a chorded mapping blocks the plain one on its key while its chord action fires, and never fires when
// the chord action has no key. Across contexts added together, the higher priority's action takes the key and, when it
// consumes input (the default), the lower one never sees it; at equal priority which one wins is unspecified.
namespace McpInputAudit
{
struct FBinding
{
    int32 Context = INDEX_NONE;
    int32 Action = INDEX_NONE;
    FString Key;
    bool bGamepad = false;
    int32 Chord = INDEX_NONE; // the chord action that must fire with it
    FString Triggers;         // its trigger classes, sorted and joined; empty: the action's own (pressed or down)
    FString MappableName;     // the player-mappable name, when it has one
};

struct FContextUse
{
    int32 Context = INDEX_NONE;
    int32 Priority = 0;
};

struct FProblem
{
    TArray<FString> Contexts;
    TArray<FString> Actions;
    TArray<bool> Consumes;          // per action: bConsumeInput
    TArray<FBinding> Bindings;
    TArray<TArray<FContextUse>> Sets; // the contexts added together, each with its priority
};

struct FIssue
{
    FString Kind; // clash, trigger_split, shadowed, tie, broken_chord, duplicate_name, no_gamepad
    FString Key;
    TArray<int32> Actions;
    TArray<int32> Contexts;
    FString Detail;
};

/** The findings, judged by rule set input (engine E5, Resources/Rules/input.dl); none, with OutError, when it does not
 *  load. */
TArray<FIssue> Audit(const FProblem& Problem, FString* OutError = nullptr);

// Whether an issue of this kind is a defect (true) or a note on a choice that may be deliberate.
bool IsDefect(const FString& Kind);
} // namespace McpInputAudit
