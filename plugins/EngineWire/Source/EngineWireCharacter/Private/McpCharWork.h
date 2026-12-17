// Copyright (c) 2025 EngineWire Contributors
#pragma once

// A Character compile's heavy work off the game thread (a boolean chain, a voxel sculpt, a bake), so the editor keeps
// drawing while it runs. The handler reads its inputs on the game thread into plain data and answers nothing yet; the
// work runs on a worker thread with that data alone (never an object, since the garbage collector runs meanwhile); what
// writes assets, reads them back and answers runs on the game thread again, inside the request's brackets
// (RunLatentReply: the caller's paths, undo and the change journal hold there as for a direct reply). A call still
// running at the transport's answer window is answered with its task, and a cancel of the request sets the run's stop
// flag, which the work reads between its steps and inside its long loops. Before a write that a cancel can no longer
// take back, the run commits (Commit): a cancel accepted first stops it with nothing written, one after it is told the
// work cannot be stopped.

#include "CoreMinimal.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProcess.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

class FMcpBridgeWebSocket;

namespace McpCharWork
{
/** One request's run: the bridge that answers it and the stop flag its cancel sets. A copy may cross threads; Owner is
 *  only resolved on the game thread. */
struct FRun
{
	TWeakObjectPtr<UEngineWireSubsystem> Owner;
	FString RequestId;
	FString Action;
	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Stop = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	TSharedRef<std::atomic<float>, ESPMode::ThreadSafe> Reached = MakeShared<std::atomic<float>, ESPMode::ThreadSafe>(0.0f); // the last progress sent

	/** Whether the caller cancelled the request, from any thread. */
	bool Stopped() const { return Stop->load(std::memory_order_relaxed); }
	/** The flag itself, for the loops of the work. */
	const std::atomic<bool>* Flag() const { return &Stop.Get(); }
	/** Progress for the request's task, from any thread: it is sent from the game thread. */
	void Progress(float Percent, const FString& Text) const
	{
		Reached->store(Percent, std::memory_order_relaxed);
		AsyncTask(ENamedThreads::GameThread, [Weak = Owner, Id = RequestId, Percent, Text]()
		{
			if (UEngineWireSubsystem* Bridge = Weak.Get()) Bridge->SendProgressUpdate(Id, Percent, Text);
		});
	}
};

/** The run made stoppable (again, after a Commit, for a later stage that may still be cut short): from now on a cancel
 *  of its request sets its stop flag, at once when the request was cancelled already. */
inline void Reopen(UEngineWireSubsystem& Self, const FRun& Run)
{
	const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Stop = Run.Stop;
	if (!Run.RequestId.IsEmpty() && !Self.RegisterAutomationRequestCancellation(Run.RequestId, [Stop]() { Stop->store(true); })) Stop->store(true);
}

/** A run begun on the game thread: from now on a cancel of RequestId sets its stop flag (at once when the request was
 *  cancelled already). */
inline FRun Begin(UEngineWireSubsystem& Self, const FString& RequestId, const TCHAR* Action)
{
	FRun Run;
	Run.Owner = &Self;
	Run.RequestId = RequestId;
	Run.Action = Action;
	Reopen(Self, Run);
	return Run;
}

/** The memory the compiles running at once may hold together: half the machine's physical memory. Each compile has
 *  passed its own ceiling; this keeps several from passing the machine's. */
struct FShare
{
	FCriticalSection Lock;
	int64 Held = 0;
	TArray<uint64> Waiting; // tickets, in the order the runs asked
	uint64 NextTicket = 0;
	static FShare& Get()
	{
		static FShare Share;
		return Share;
	}
	static int64 Cap() { return int64(FPlatformMemory::GetStats().TotalPhysical / 2); }
};

/** A run's part of the share, given back when the last copy goes: with its workspace, once its answer is sent. */
struct FHold
{
	int64 Bytes = 0;
	explicit FHold(int64 InBytes) : Bytes(InBytes) {}
	~FHold()
	{
		FShare& Share = FShare::Get();
		FScopeLock Lock(&Share.Lock);
		Share.Held -= Bytes;
	}
};
using FHoldPtr = TSharedPtr<FHold, ESPMode::ThreadSafe>;

/** Worker thread: waits until Bytes fit in the share beside what the running compiles hold (first come, first served;
 *  a run alone always fits), saying so in its progress. Null once the run is stopped while it waits. */
inline FHoldPtr Reserve(const FRun& Run, int64 Bytes)
{
	FShare& Share = FShare::Get();
	uint64 Ticket = 0;
	{
		FScopeLock Lock(&Share.Lock);
		Ticket = Share.NextTicket++;
		Share.Waiting.Add(Ticket);
	}
	for (int32 Polls = 0;; ++Polls)
	{
		int64 Held = 0;
		{
			FScopeLock Lock(&Share.Lock);
			if (Run.Stopped())
			{
				Share.Waiting.Remove(Ticket);
				return nullptr;
			}
			if (Share.Waiting[0] == Ticket && (Share.Held == 0 || Share.Held + Bytes <= FShare::Cap()))
			{
				Share.Waiting.RemoveAt(0);
				Share.Held += Bytes;
				return MakeShared<FHold, ESPMode::ThreadSafe>(Bytes);
			}
			Held = Share.Held;
		}
		if (Polls == 20) // said once it has waited a second: a run's earlier stage gives its share back as it answers
		{
			Run.Progress(Run.Reached->load(std::memory_order_relaxed), FString::Printf(TEXT("waiting for memory: it needs about %.2f GB, and the compiles running now hold %.2f GB of the %.2f GB they share"),
				double(Bytes) / double(1 << 30), double(Held) / double(1 << 30), double(FShare::Cap()) / double(1 << 30)));
		}
		FPlatformProcess::Sleep(0.05f);
	}
}

/** Game thread: Work on a worker thread of its own once the about Bytes it holds fit in the share (Reserve), then Next
 *  on the game thread inside the request's brackets; the share is held until Next has answered. Work touches no object
 *  and does not run once the run is stopped while it waits; Next stays on the game thread (it may hold objects) and does
 *  not run once the bridge is gone (the editor shut down meanwhile). The module keeps both until they end (Drain). */
void Then(const FRun& Run, int64 Bytes, TFunction<void()> Work, TFunction<void(UEngineWireSubsystem&)> Next);

/** Module shutdown, on the game thread: every run stopped, its worker joined and each completion still to come answered
 *  at once (a stopped run answers CANCELLED, having written nothing), so no code of the module runs after it unloads. */
void Drain();

/** The run ended, before its answer: a later cancel has nothing to stop. */
inline void End(UEngineWireSubsystem& Self, const FRun& Run)
{
	Self.ClearAutomationRequestCancellation(Run.RequestId);
}

/** Whether the caller cancelled the run, on the game thread: its stop flag, or a cancel the transport has already
 *  told the caller about (claimed) and whose callbacks have not run yet. */
inline bool Cancelling(UEngineWireSubsystem& Self, const FRun& Run)
{
	return Run.Stopped() || (!Run.RequestId.IsEmpty() && Self.IsAutomationRequestCancellationClaimed(Run.RequestId));
}

/** The point of no return, on the game thread, right before the first write that a cancel can no longer take back:
 *  true when the run goes on (a cancel from now on is refused as already running past it), false when the caller
 *  cancelled first (answer Cancelled, having written nothing). */
inline bool Commit(UEngineWireSubsystem& Self, const FRun& Run)
{
	return !Run.Stopped() && (Run.RequestId.IsEmpty() || Self.CommitAutomationRequest(Run.RequestId));
}

/** The answer to a run whose caller cancelled it: CANCELLED, saying what was written and what was not. */
inline void Cancelled(UEngineWireSubsystem& Self, const FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& What, const TSharedPtr<FJsonObject>& Result = nullptr)
{
	End(Self, Run);
	Self.SendAutomationResponse(Socket, Run.RequestId, false, FString::Printf(TEXT("Cancelled: %s"), *What), Result, TEXT("CANCELLED"));
}

/** The error answer of a run. */
inline void Failed(UEngineWireSubsystem& Self, const FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& Why, const FString& Code)
{
	End(Self, Run);
	Self.SendAutomationError(Socket, Run.RequestId, Why, Code);
}

/** Whether OutputPackage is one of the packages a compile reads (Sources): it is never replaced by what is made from
 *  them (INVALID_ARGUMENT, as McpCheckOwnOutputPath words it), whether that source is loaded or not. */
inline bool ReadsFrom(const FString& OutputPackage, TArrayView<const FString> Sources, FString& OutError, FString& OutCode)
{
	for (const FString& Source : Sources)
	{
		if (!Source.IsEmpty() && Source.Equals(OutputPackage, ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("%s is the asset this compile reads from; give another output path. Nothing was changed."), *OutputPackage);
			OutCode = TEXT("INVALID_ARGUMENT");
			return true;
		}
	}
	return false;
}
} // namespace McpCharWork
