// Copyright (c) 2025 EngineWire Contributors
//
// A test_corrections run in progress (McpLagCompCorrections.cpp drives it frame by frame): the tracked copies, the
// packet emulation set on each net driver (restored by Finish), and the engine's correction lines as they are logged.

#pragma once

#include "CoreMinimal.h"
#include "Engine/NetDriver.h"
#include "LagComp/McpLagComp.h"
#include "LagComp/McpLagCompCorrectionLog.h"

class APawn;

namespace McpLagComp
{
// An actor's server copy and its copy in one client world (null for a client in a process of its own), with their
// paths for the lag compensation fit.
struct FCopy
{
	TWeakObjectPtr<AActor> Server, Client;
	TArray<FTimedPos> ServerPath, ClientPath;
	// The client's move time stamp when the run started (a character the client controls; -1 otherwise): a correction
	// names the move it corrects by its stamp, so it is judged at the time of that move, not when its line was logged.
	double StampAtStart = -1.0;
};

struct FCorrectionRun
{
	FCorrections Run;
	TArray<FCopy> Copies;
	TArray<TPair<TWeakObjectPtr<UNetDriver>, FPacketSimulationSettings>> Saved;
	TSharedPtr<FCorrectionLog> Log = MakeShared<FCorrectionLog>();
	TArray<TWeakObjectPtr<APawn>> Driven;
	TWeakObjectPtr<AActor> Target;
	FVector Dv = FVector::ZeroVector;
	int32 OldShow = 0;
	double Start = 0.0;
	// A client frame longer than the server's MaxMoveDeltaTime: the client moves it for MaxMoveDeltaTime and the server
	// for its whole length, up to p.NetServerMaxMoveDeltaTimeScalar times that, so the move comes back corrected by the
	// pawn's speed times the difference (ExpectedCm) however well the client predicts. One correction is put down to it.
	struct FLongFrame
	{
		double At = 0.0, Length = 0.0, ExpectedCm = 0.0;
		bool bUsed = false;
	};
	TArray<FLongFrame> LongFrames;
	double MaxMoveS = 0.125, ServerMoveScalar = 1.75, AcceptCm = 1.732;
};

/** Packet emulation on Driver for the run: LagMs and JitterMs on what it sends, LossPercent of it lost; with bIncoming
 * the same on what it receives too (the other side is out of reach, in a process of its own). */
void SetEmulation(FCorrectionRun& State, UNetDriver* Driver, double LagMs, double JitterMs, double LossPercent, bool bIncoming);

/** Where Track's steady window starts, in its moves' time (see McpLagCompCorrectionRun.cpp). */
double QuietStart(const FCorrectionRun& State, const FCorrectionTrack& Track);

/** Each correction logged since the last call, counted on the track it belongs to. */
void Drain(FCorrectionRun& State);

/** Emulation and p.NetShowCorrections back as they were, the last corrections counted, and the rewind fits. */
void Finish(FCorrectionRun& State);
} // namespace McpLagComp
