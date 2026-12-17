// Copyright (c) 2025 EngineWire Contributors
// The runs' threads and completions, kept by the game thread until each has finished, so the module never unloads
// under one: Drain stops every run, joins its worker, and answers each completion still to come before it returns.

#include "McpCharWork.h"

#include "Async/TaskGraphInterfaces.h"
#include "Editor.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "TimerManager.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"

namespace McpCharWork
{
namespace
{
/** A run's worker: its body, dropped on its own thread as it ends, so nothing of it is left once the thread is joined. */
class FWorker final : public FRunnable
{
public:
	TFunction<void()> Body;
	virtual uint32 Run() override
	{
		Body();
		Body.Reset();
		return 0;
	}
};

/** One Then, from the call to its answer. Only the game thread touches it. */
struct FSlot
{
	FRun Run;
	FWorker Worker;
	TUniquePtr<FRunnableThread> Thread;
	TFunction<void(UEngineWireSubsystem&)> Next;
	FTimerHandle Later;
};

/** The slots in flight and whether the module is unloading. Game thread only. */
struct FSlots
{
	TMap<uint64, TUniquePtr<FSlot>> Live;
	uint64 NextId = 0;
	bool bDraining = false;
	static FSlots& Get()
	{
		static FSlots Slots;
		return Slots;
	}
};

/** Whether the editor is somewhere an asset must not be written: a package being saved or loaded, or the garbage
 *  collector running (the bridge holds its requests back then too). */
bool Unsettled()
{
	return UE::IsSavingPackage() || IsGarbageCollecting() || IsAsyncLoading();
}

/** Game thread: the slot's worker is done (joined), and its Next runs inside the request's brackets, now or, when another
 *  request's dispatch is open (an engine wait ran this) or the editor is unsettled, on a later tick; once drained, at once. */
void Finish(uint64 Id)
{
	FSlots& Slots = FSlots::Get();
	TUniquePtr<FSlot>* Found = Slots.Live.Find(Id);
	if (!Found) return;
	FSlot& Slot = **Found;
	UEngineWireSubsystem* Owner = Slot.Run.Owner.Get();
	if (Owner && (Owner->IsProcessingAutomationRequest() || Unsettled()) && !Slots.bDraining && GEditor)
	{
		// Waiting here, not inside the bridge's own deferral, keeps this module's code where Drain can reach it.
		Slot.Later = GEditor->GetTimerManager()->SetTimerForNextTick([Id]() { Finish(Id); });
		return;
	}
	TUniquePtr<FSlot> Done = MoveTemp(*Found);
	Slots.Live.Remove(Id);
	if (Done->Thread) Done->Thread->WaitForCompletion();
	if (!Owner) return; // the bridge is gone (the editor shut down): nothing to answer
	if (Owner->IsProcessingAutomationRequest()) Done->Next(*Owner); // drained inside a dispatch: answered there
	else Owner->RunLatentReply(Done->Run.RequestId, Done->Run.Action, [Owner, Next = MoveTemp(Done->Next)]() { Next(*Owner); });
}
} // namespace

bool Then(const FRun& Run, TFunction<void()> Work, TFunction<void(UEngineWireSubsystem&)> Next)
{
	FSlots& Slots = FSlots::Get();
	const uint64 Id = Slots.NextId++;
	TUniquePtr<FSlot> Slot = MakeUnique<FSlot>();
	Slot->Run = Run;
	Slot->Next = MoveTemp(Next);
	// The worker's part holds no object and nothing of the game thread's.
	Slot->Worker.Body = [Id, Work = MoveTemp(Work)]() mutable
	{
		Work();
		Work.Reset();
		AsyncTask(ENamedThreads::GameThread, [Id]() { Finish(Id); });
	};
	if (Slots.bDraining) Run.Stop->store(true);
	FSlot& Kept = *Slots.Live.Add(Id, MoveTemp(Slot));
	// Below the game thread, as the engine's background workers are: the editor keeps its frame while a compile runs.
	Kept.Thread.Reset(FRunnableThread::Create(&Kept.Worker, TEXT("McpCharWork"), 0, TPri_BelowNormal));
	if (Kept.Thread) return true;
	// No thread to be had: nothing was started, and the caller answers.
	Slots.Live.Remove(Id);
	return false;
}

void Drain()
{
	FSlots& Slots = FSlots::Get();
	Slots.bDraining = true;
	// Every run stopped: its work ends at its next check.
	for (const TPair<uint64, TUniquePtr<FSlot>>& Pair : Slots.Live) Pair.Value->Run.Stop->store(true);
	while (Slots.Live.Num() > 0)
	{
		TArray<uint64> Ids;
		Slots.Live.GetKeys(Ids);
		for (const uint64 Id : Ids)
		{
			if (TUniquePtr<FSlot>* Found = Slots.Live.Find(Id))
			{
				(*Found)->Run.Stop->store(true); // a later stage Then began while draining
				if ((*Found)->Thread) (*Found)->Thread->WaitForCompletion();
				if (GEditor && (*Found)->Later.IsValid()) GEditor->GetTimerManager()->ClearTimer((*Found)->Later);
			}
		}
		// The workers' completions and progress, posted to this thread, run now: each stopped run answers CANCELLED.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		Slots.Live.GetKeys(Ids);
		for (const uint64 Id : Ids) Finish(Id);
	}
}
} // namespace McpCharWork
