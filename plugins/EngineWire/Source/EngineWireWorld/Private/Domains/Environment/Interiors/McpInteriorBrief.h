// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Environment/Interiors/McpInterior.h"

namespace McpInterior
{
// The farthest "near ... within" a relation may ask, cm: the layout's model counts it in whole centimetres.
constexpr double MaxNearCm = 100000.0;
// The most rules a room's pinned brief holds.
constexpr int32 MaxBriefRules = 64;

// The user's brief (McpInteriorBrief.cpp): the rules as the user asked them, apart from the rules a call checks, which
// the caller may have loosened (an armchair relabelled to side access). A rule is an item's place or access, or a
// relation; pinned per room for the editor session, so a later call is judged against it too.
struct FBriefRule
{
    FString Kind; // place, access, near, facing, on
    FString A, B;
    EPlace Place = EPlace::Any;
    bool bFront = true;
    double Within = 0.0; // near: cm; facing: degrees
    FString Text;        // as the reply says it
};

// One brief rule as the call checks it: entailed by the rules checked (on the rule lattice, or proved on the CP-SAT
// model), or loosened, with what was checked instead and whether it holds on what stands.
struct FBriefCheck
{
    FBriefRule Rule;
    bool bEntailed = false;
    FString Decided;  // lattice, model (proved on CP-SAT), witness (a layout holding the rules asked breaks it), undecided
    FString AsChecked; // the rule the call checked in its place, or "dropped"
    int32 Holds = -1;  // on what stands: 1 holds, 0 broken, -1 not judged (nothing stands)
};

/** brief {items: [{name, place, access, on}], relations}: false with the refusal. */
bool ReadBrief(const TSharedPtr<FJsonObject>& Payload, TArray<FBriefRule>& Out, FString& Why);
/** The rules a call checks, in the brief's terms: its items' place, access and on, and its relations (audit_interior:
    each of Audited walked to at its front when in Front, else at a side). */
TArray<FBriefRule> RulesOf(const TSharedPtr<FJsonObject>& Payload, const TArray<AActor*>* Audited = nullptr, const TSet<AActor*>* Front = nullptr);
/** McpInteriorBriefPin.cpp: into Out, the brief pinned for this room (its roomActor, else its box, in this level) joined
    with Given, the payload's (briefReset drops the pinned one first), and pinned; empty, and nothing pinned, when there
    is none. False with why, the pinned brief left as it was, when the join would hold more than MaxBriefRules. */
bool PinBrief(UWorld* World, const FRoom& Room, const TSharedPtr<FJsonObject>& Payload, const TArray<FBriefRule>& Given, TArray<FBriefRule>& Out, FString& Why);
/** Each brief rule against the rules checked: on the lattice, then, with Spec (a laid room's), by CP-SAT, the proofs
    together within Seconds. */
TArray<FBriefCheck> Entail(const TArray<FBriefRule>& Brief, const TArray<FBriefRule>& Checked, const FLayoutSpec* Spec, const TArray<FAsked>* Asked,
                           double Seconds = 20.0);
/** The brief's rules judged on what stands, into Checks' Holds; the failures noted in Verdict under brief. */
void JudgeBrief(UWorld* World, const FRoom& Room, const TArray<AActor*>& Actors, const TArray<AActor*>& Obstacles, TArray<FBriefCheck>& Checks, FVerdict& Verdict);
/** brief {rules, entailed, loosened: [{rule, asChecked, decided, holds}]} into Result; the sentence naming the loosenings. */
FString BriefReply(FJsonObject& Result, const TArray<FBriefCheck>& Checks);
/** Whether a layout holds Spec's rules and breaks Spec.Break (McpInteriorEntail.cpp): Layout (not entailed), Impossible
    (entailed), else undecided. */
EOutcome Breaks(const FLayoutSpec& Spec, double Seconds);
} // namespace McpInterior
