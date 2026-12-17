// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Orbits/McpOrbitAudit.h"

#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UWorld;

// What compile_orbits and audit_orbits share around the proof (McpOrbitRequest.cpp): the level they work on, the
// proof's options and bounds, and the proof itself, run off the game thread under the request's one deadline.
namespace McpOrbit
{
/** The longest span a proof covers, in game seconds (about 11.6 days of play). */
constexpr double MaxSpanSeconds = 1.0e6;

/** The editor level; null with the refusal sent: EDITOR_NOT_READY, or while Play runs EDITOR_STATE_MISMATCH for a call
 *  that changes the level (bChanges: the code the gateway refuses such a call with during Play, here for Play started
 *  after the gateway let the call through) and PIE_ACTIVE for a read. */
UWorld* OrbitWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, bool bChanges);

/** spanSeconds (game seconds; ProveOffThread makes them orbit seconds), insertionErrorCm, velocityErrorFraction,
 *  maxDepth, maxSegments, budgetMs and toleranceCm, each brought within its bounds; false with Why for a span that is
 *  not a number from 0 to MaxSpanSeconds (INVALID_ARGUMENT). */
bool ReadProofOptions(const TSharedPtr<FJsonObject>& Payload, FAuditOptions& Out, FString& Why);

/** Each body's actor location in the level, by the director's body list (unset for an empty slot). */
TArray<TOptional<TV3<double>>> PlacedOf(const AActor& Director);

/** AuditSystem of System on a worker thread (plain data only crosses), then Then on the game thread with its report, as
 *  the request's latent reply. Options.SpanSeconds is in game seconds here and is made orbit seconds by the system's
 *  timeScale. */
void ProveOffThread(UEngineWireSubsystem& Bridge, const FString& RequestId, const FString& Action, const FSystem& System, FAuditOptions Options,
                    const McpPhysicsLatent::FDeadline& Deadline, TFunction<void(UEngineWireSubsystem&, const TSharedPtr<FJsonObject>&)> Then);

/** What a proof was of, for its latent reply to find again: the level it was judged in, the director by its path (a
 *  name that a Blueprint compile replacing the instance keeps, as an undo and a redo do), the system read from it and
 *  where its bodies stood. */
struct FProved
{
    TWeakObjectPtr<UWorld> World;
    FString Director;
    FSystem System;
    TArray<TOptional<TV3<double>>> Placed;
};

/** The proof's director, found again by its path in the level the proof was judged in; null with Why and Code
 *  LEVEL_CHANGED when another level is open, or the director no longer holds the system proved or a body no longer
 *  stands where it stood (an undo, an edit, another compile), or ACTOR_NOT_FOUND when no orbit director answers to it
 *  (undone or deleted). A reply never vouches for a system the level no longer holds. */
const AActor* FindProved(const FProved& Proved, FString& Why, FString& Code);

/** The reply's sentence on the proof: its verdict, and the budget that stopped it, if one did. */
FString ProofSentence(const TSharedPtr<FJsonObject>& Audit);
} // namespace McpOrbit
