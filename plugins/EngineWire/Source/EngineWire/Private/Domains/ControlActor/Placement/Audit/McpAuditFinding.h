#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

class AActor;
class UWorld;
namespace McpAuditCache { class FSession; }

// One actor's audit_placement finding: its worst problem (kind, issue, severity in world units) and the lists that go
// with it. One per actor, so flagged counts actors rather than complaints.
struct FMcpPlacementFinding
{
    FString ActorName;
    FString Kind;
    FString Issue;
    double Severity = 0.0;
    bool bHasSuggestedZ = false;
    double SuggestedZ = 0.0;
    TArray<TSharedPtr<FJsonValue>> CoplanarFaces;
    TArray<TSharedPtr<FJsonValue>> Overlaps;
    TArray<TSharedPtr<FJsonValue>> ContentIssues;
    TArray<FString> ContentKinds;
};

namespace McpContentAudit
{
// One thing an actor shows unfinished: its kind (default_material, placeholder_text, duplicate), the component showing
// it (empty for the whole actor), the sentence naming it and its fix, and the size in cm of what shows it.
struct FIssue
{
    FString Kind;
    FString Component;
    FString Issue;
    double Size = 0.0;
    FString Cause; // default_material: no_material, grid_material, wrong_domain, compile_failed, usage_missing, usage_unsaved
};

/** Adds what Actor's visible parts show unfinished: a slot that draws the default grid material (McpDrawnMaterial's
 *  causes, and a usage flag not saved, which draws it in play and a cooked game), a text still reading "Text"; and what
 *  it shows broken once it plays (McpContentAuditBroken.cpp): t_pose, uv_inversion, physics_no_collision,
 *  physics_falls_forever, physics_start_penetration. Judged by rule set content; false with OutError when it does not
 *  run. */
bool FindUnfinished(const AActor* Actor, TArray<FIssue>& Out, FString& OutError);
/** The same for each of Actors in one run of the rule set, Out[i] for Actors[i]. */
bool FindUnfinished(TArrayView<const AActor* const> Actors, TArray<TArray<FIssue>>& Out, FString& OutError);
/** Another actor drawing the same meshes at the same transform as Actor (a copy pasted onto it), or null. */
const AActor* FindTwin(const AActor* Actor);
/** Where Actor's parts stand and what they draw, as two hashes that change when it moves or redraws. OutStood gets its
 *  location, and in W the bottom of what it draws, when it draws anything. */
void Fingerprint(const AActor* Actor, uint32& OutWhere, uint32& OutDrawn, FVector4* OutStood = nullptr);
/** The duplicate kind's sentence for Copy drawn on top of Original. */
FString DuplicateIssue(const AActor* Copy, const AActor* Original);

// Folds into Findings what each actor shows that was never finished: default_material (a visible mesh slot drawing the
// engine's default grid), placeholder_text (a text render still reading the engine default "Text") and duplicate (an
// exact copy of another actor in the same place, drawn twice). FindingIndex gains every actor it adds a finding for.
// False with OutError when the content rule set does not run.
bool MergeContent(UWorld* World, const FString& NameFilter, TArray<FMcpPlacementFinding>& Findings,
                  TMap<const AActor*, int32>& FindingIndex, McpAuditCache::FSession& Cache, FString& OutError);
}
