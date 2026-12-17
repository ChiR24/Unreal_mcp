// Copyright (c) 2025 EngineWire Contributors
#pragma once

// A Character compile's heavy work off the game thread (a boolean chain, a voxel sculpt, a bake), so the editor keeps
// drawing while it runs. The handler reads its inputs on the game thread into plain data and answers nothing yet; the
// work runs on a worker thread with that data alone (never an object, since the garbage collector runs meanwhile); what
// writes assets, reads them back and answers runs on the game thread again, inside the request's brackets
// (RunLatentReply: the caller's paths, undo and the change journal hold there as for a direct reply). A call still
// running at the transport's answer window is answered with its task, and a cancel of the request sets the run's stop
// flag, which the work reads between its steps and inside its long loops.

#include "CoreMinimal.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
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

	/** Whether the caller cancelled the request, from any thread. */
	bool Stopped() const { return Stop->load(std::memory_order_relaxed); }
	/** The flag itself, for the loops of the work. */
	const std::atomic<bool>* Flag() const { return &Stop.Get(); }
	/** Progress for the request's task, from any thread: it is sent from the game thread. */
	void Progress(float Percent, const FString& Text) const
	{
		AsyncTask(ENamedThreads::GameThread, [Weak = Owner, Id = RequestId, Percent, Text]()
		{
			if (UEngineWireSubsystem* Bridge = Weak.Get()) Bridge->SendProgressUpdate(Id, Percent, Text);
		});
	}
};

/** A run begun on the game thread: from now on a cancel of RequestId sets its stop flag (at once when the request was
 *  cancelled already). */
inline FRun Begin(UEngineWireSubsystem& Self, const FString& RequestId, const TCHAR* Action)
{
	FRun Run;
	Run.Owner = &Self;
	Run.RequestId = RequestId;
	Run.Action = Action;
	const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Stop = Run.Stop;
	if (!RequestId.IsEmpty() && !Self.RegisterAutomationRequestCancellation(RequestId, [Stop]() { Stop->store(true); })) Stop->store(true);
	return Run;
}

/** Work on a worker thread, then Next on the game thread inside the request's brackets. Work touches no object; Next
 *  does not run once the bridge is gone (the editor shut down meanwhile). */
inline void Then(const FRun& Run, TFunction<void()> Work, TFunction<void(UEngineWireSubsystem&)> Next)
{
	Async(EAsyncExecution::Thread, [Run, Work = MoveTemp(Work), Next = MoveTemp(Next)]() mutable
	{
		Work();
		AsyncTask(ENamedThreads::GameThread, [Run, Next = MoveTemp(Next)]() mutable
		{
			if (UEngineWireSubsystem* Owner = Run.Owner.Get())
			{
				Owner->RunLatentReply(Run.RequestId, Run.Action, [Owner, Next]() { Next(*Owner); });
			}
		});
	});
}

/** The run ended, before its answer: a later cancel has nothing to stop. */
inline void End(UEngineWireSubsystem& Self, const FRun& Run)
{
	Self.ClearAutomationRequestCancellation(Run.RequestId);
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
