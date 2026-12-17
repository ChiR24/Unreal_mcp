// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Orbits/McpOrbitAudit.h"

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

/** The editor level; null with the refusal sent (EDITOR_NOT_READY, or PIE_ACTIVE while Play runs). */
UWorld* OrbitWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket);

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

/** The reply's sentence on the proof: its verdict, and the budget that stopped it, if one did. */
FString ProofSentence(const TSharedPtr<FJsonObject>& Audit);
} // namespace McpOrbit
