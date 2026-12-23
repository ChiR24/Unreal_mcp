// Copyright (c) 2025 EngineWire Contributors
#pragma once

// Lag compensation and server rollback as the engine provides them. Networked physics prediction (Project Settings >
// Physics > Physics Prediction) keeps client and server on one physics tick and, for actors replicated with
// Resimulation, caches a history of physics states (FRewindData) to rewind to and resimulate from when the server
// disagrees; the history spans MaxSupportedLatencyPrediction of round trip in fixed async steps, so it needs async
// physics and a latency it covers. Character movement is lag-compensated by the server checking each client move
// against its own; a client trusted with its position, or a server that ignores move errors, is no longer the
// authority. The judge is pure; McpLagCompState.cpp reads the settings, the level, Blueprints and a running game.

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class FMcpBridgeWebSocket;
class AActor;
class UWorld;
class UBlueprint;
class UEngineWireSubsystem;

namespace McpLagComp
{
// A replicated actor whose root body simulates physics: its physics replication mode (default,
// predictive_interpolation, resimulation, none) and whether it is a pawn.
struct FPhysicsActor
{
	FString Name, Mode;
	bool bPawn = false;
};

// How an owning client delivers its inputs, as the engine scales it (np2 console variables, or an actor's network
// physics settings overrides). Inputs and BufferMs are the floor the scaling returns to on a quiet network; InputsMax and
// BufferMaxMs the ceiling it climbs to after holes; InputsStart what a game starts with (RedundantInputs + 1).
struct FDelivery
{
	FString Actor; // empty: the project's console variables
	int32 Inputs = 1, InputsStart = 1, InputsMax = 1;
	double BufferMs = 0.0, BufferMaxMs = 0.0;
	bool bDynamicInputs = false, bDynamicBuffer = false;
	TArray<FString> Overrides; // the settings an actor overrides
};

struct FFacts
{
	bool bPredictionAvailable = false, bModeAvailable = false;
	bool bPrediction = false, bHistoryCapture = false, bAsync = false;
	double StepMs = 0.0, MaxLatencyMs = 0.0;
	// The round trip the game must survive, when asked about (negative: not judged).
	double TargetLatencyMs = -1.0;
	TArray<FPhysicsActor> PhysicsActors;
	int32 Characters = 0;
	// Characters the server trusts with their movement: "Name (flag)".
	TArray<FString> ClientAuthority;
	bool bGnmClientAuthoritative = false, bGnmTimeDiscrepancy = false;
	// A running game world: whether its physics keeps a history, and how many frames it can rewind.
	bool bGameWorld = false, bRewindCheck = false, bRewindRunning = false;
	int32 RewindFrames = 0;
	// The owning client's input delivery (np2 console variables) and the network it must survive besides the round trip.
	bool bDeliveryKnown = false, bInOrder = false;
	int32 LossBurst = 0;
	double JitterMs = 0.0;
	FDelivery Delivery;
	TArray<FDelivery> ActorDeliveries; // actors whose network physics settings change their delivery
};

// A rollback sync test (GGPO's SyncTest) in a running game: each body's state recorded every physics step, the
// engine's rewind history read back for the same steps, then a rewind of RewindFrames and a resimulation compared step
// by step with what was recorded. A server rollback is sound only when both match.
struct FRollback
{
	int32 Bodies = 0, Recorded = 0, AskedFrom = -1, RewoundTo = -1, Resimulated = 0;
	int32 HistoryChecked = 0, HistoryMismatched = 0, HistoryWorstFrame = -1, ResimCompared = 0, WorstFrame = -1, FirstFrame = -1;
	double HistoryErrorCm = 0.0, ResimErrorCm = 0.0, ToleranceCm = 0.5, TravelCm = 0.0;
	FString WorstActor, HistoryWorstActor;
	bool bTimedOut = false;
	// A late input replayed in the resimulation: resimulated states are then judged against the original moved by the
	// velocity change carried through each step's drag and length, and the change must show (LateEffectCm).
	bool bLate = false, bLateApplied = false;
	FString LateActor;
	FVector LateDvCmS = FVector::ZeroVector;
	double LateEffectCm = 0.0, LateExpectedCm = 0.0;
	// With a late input, the other bodies are compared only on the steps before this one (-1: on every step): from the
	// step the late body starts off its original path by more than the tolerance, it can touch them where it did not.
	int32 OthersComparedBefore = -1;
	bool bLeftOut = false; // a level outside the caller's paths was loaded: its bodies are not in the test
	// A body that left the simulation during the test (destroyed, streamed out, its physics recreated, made kinematic).
	FString LostBody;
	// GGPO SyncTest rounds before the last rewind: one rollback of RewindFrames steps on each of SyncRounds consecutive
	// steps, every resimulated step compared with the state it had on its latest forward simulation.
	int32 SyncRounds = 0, SyncCompared = 0, SyncWorstFrame = -1, SyncWorstRound = -1, SyncWorstFrom = -1, SyncWorstFirst = -1, SyncWorstLast = -1, SyncDtDiffer = 0;
	double SyncWorstForwardDtMs = 0.0, SyncWorstResimDtMs = 0.0;
	double SyncErrorCm = 0.0;
	FString SyncWorstActor;
};

// What test_rollback's probe records on the physics thread: each body's position at the start of each recorded and each
// resimulated step, the resimulated steps' lengths, and the late input as it was applied.
struct FRbRecord
{
	TArray<FString> Names;
	TMap<int32, TArray<FVector>> Original, Resim;
	TMap<int32, double> StepDt, OriginalDt; // resimulated and latest forward step lengths
	int32 LateIndex = INDEX_NONE;
	FVector LateDv = FVector::ZeroVector;
	bool bLateApplied = false;
	double LateDrag = 0.0;
};

/** The rollback's comparisons from what the probe recorded, into Run (which keeps the history and rewind numbers it
 * holds): the travel, and each resimulated step against the recorded one, the late body against where the change
 * carried through each step's drag and length puts it. */
void FinishRollback(const FRbRecord& Record, FRollback& Run);

// test_corrections: client-side corrections in a networked Play under simulated lag. Each tracked actor's copy in each
// client world, matched to the server's by its network GUID, with the corrections the engine sends and receives for it.
struct FCorrectionTrack
{
	FString Actor, Client;
	// bRemote: the client runs in a process of its own, so only the server's side is seen (the corrections it sends).
	bool bAutonomous = false, bDisturbed = false, bRemote = false;
	// Hitched: quiet corrections a frame longer than the server's move limit accounts for (see FCorrectionRun). Late:
	// corrections of moves after quietSeconds with nothing disturbed (the pawn stopping), outside the steady window.
	int32 Warmup = 0, Quiet = 0, After = 0, Hitched = 0, Late = 0;
	// A client's own pawn, in its moves' time from the start: when it reached its full speed (-1: never), and where the
	// steady window judged by steady_corrections starts (a round trip and the server's adjustment interval later).
	// QuietUntilS: the move time quietSeconds came at (-1: not reached, or not a client's own pawn), where it ends.
	double SteadyAtS = -1.0, QuietFromS = 0.0, QuietUntilS = -1.0;
	double MaxCm = 0.0, FirstAfterS = -1.0, LastAfterS = -1.0, FinalCm = 0.0, MaxDivergenceCm = 0.0;
	// A copy the client only shows (simulated): how far behind the server it is shown, which is how far a server must
	// rewind a hit check on it (lag compensation), and how far it is off at no rewind and at that rewind.
	double ViewDelayMs = -1.0, ViewErrorNowCm = -1.0, ViewErrorRewoundCm = -1.0, ViewTravelCm = 0.0;
};

struct FTimedPos
{
	double At = 0.0;
	FVector Pos = FVector::ZeroVector;
};

/** Lag compensation's rewind (Bernier, "Latency Compensating Methods", 2001): the delay at which the server's history of
 * an actor best matches what a client showed of it, searched over 0 to MaxDelayS, with the mean error at no rewind and
 * at that delay. Leaves Track's view fields unset when fewer than 10 client samples fall inside the history. */
void FitViewDelay(const TArray<FTimedPos>& Server, const TArray<FTimedPos>& Client, double MaxDelayS, FCorrectionTrack& Track);

struct FCorrections
{
	double LatencyMs = 0.0, JitterMs = 0.0, LossPercent = 0.0, WarmupSeconds = 0.5, QuietSeconds = 1.0, Seconds = 4.0, ToleranceCm = 5.0, MaxQuietPerSecond = 0.5;
	double SettleSeconds = 1.0, DisturbAt = -1.0;
	int32 Clients = 0, ServerErrors = 0, RemoteClients = 0;
	bool bDriven = false, bDisturbApplied = false;
	bool bLeftOut = false; // a level outside the caller's paths was loaded: its actors are not in the run
	FString Disturbed;
	TArray<FCorrectionTrack> Tracks;
};

/** The running networked Play's server world (listen or dedicated), or null. */
UWorld* ServerWorld();

/** Actor's copy in Client: by its network GUID, else (a level's own actors) by name and class. */
AActor* ClientCopy(UWorld& Server, UWorld& Client, AActor& Actor);

/** verdict, problems (steady_corrections, disturbance_uncorrected, slow_correction, diverged, not_settled, view_not_rewindable) and each track. */
TSharedPtr<FJsonObject> VerifyCorrections(const FCorrections& Run);

/** verdict, problems (history_mismatch, history_unchecked, resim_diverges, no_resim, history_short, late_input_ignored) and the numbers. */
TSharedPtr<FJsonObject> VerifyRollback(const FRollback& Run);

/** The frames of history the settings ask for (the engine's GetPhysicsHistoryCount). */
int32 HistoryFrames(const FFacts& Facts);

/** The project's delivery from the np2 console variables (false where this engine has none), and an actor's where its
 * network physics settings component overrides it (false when it overrides nothing that changes delivery). */
bool ReadDelivery(double StepMs, FDelivery& Out);
bool ReadActorDelivery(const AActor& Actor, const FString& Name, const FDelivery& Project, double StepMs, FDelivery& Out);

/** Model checks the client's input delivery under the target network (McpLagCompDelivery.cpp): input_hole and
 * rewind_past_history at the scaling's floor and input_hole_persists at its ceiling, each with the shortest schedule
 * that leads there, for the project and each actor that overrides its delivery. */
TSharedPtr<FJsonObject> CheckDelivery(const FFacts& Facts, TArray<TSharedPtr<FJsonValue>>& Problems);

/** One delivery checked at the scaling's floor and, with a hole where it scales, its ceiling: bUnproven when a goal
 * left unreached was not searched to the end (state cap, delays past the model, or the checker not running). */
TSharedPtr<FJsonObject> CheckDeliveryAt(const FFacts& Facts, const FDelivery& Delivery, bool& bHole, bool& bPast, bool& bPersists, bool& bUnproven);

/** verdict, problems, notes and the setup as read. */
TSharedPtr<FJsonObject> Verify(const FFacts& Facts);

/** The physics settings, the editor level, Blueprints under Paths and ClassPaths, and a running game world. */
FFacts ReadFacts(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, double TargetLatencyMs);

/** Each actor in scope: the editor level's (by label, no Blueprint), then the class defaults of the Blueprints under
 * Paths and of ClassPaths (by class name, with the Blueprint that owns them, when one does). */
void ForEachInScope(const TArray<FString>& Paths, const TArray<FString>& ClassPaths, TFunctionRef<void(AActor&, const FString&, UBlueprint*)> Visit);

/** Whether this engine's actors have a physics replication mode (AActor::PhysicsReplicationMode). */
bool ModeAvailable();

/** An actor's physics replication mode value, and setting it (where the engine has one). */
int64 GetMode(const AActor& Actor);
void SetMode(AActor& Actor, int64 Value);

/** A physics replication mode's name for its engine value. */
FString ModeName(int64 Value);

/** A physics replication mode's engine value for its name (-1 when unknown). */
int32 ModeValue(const FString& Name);

/** A request's string list field, and the facts a verify or configure reads for it (paths default to /Game). */
TArray<FString> LagStrings(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field);
FFacts LagRead(const TSharedPtr<FJsonObject>& Payload);

bool HandleVerifyLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTestRollback(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleTestCorrections(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureLagCompensation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpLagComp
