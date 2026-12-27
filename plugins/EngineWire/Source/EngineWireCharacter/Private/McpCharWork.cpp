// Copyright (c) 2025 EngineWire Contributors
// The runs' threads and completions, kept by the game thread until each has finished, so the module never unloads
// under one. A worker posts nothing to the game thread: it marks itself done and leaves its progress in its run, and the
// module's ticker sends that progress and answers the finished runs. Drain stops every run, joins its worker and
// answers each completion still to come before it returns, without running the game thread's queue, so it holds inside
// a game-thread task too.

#include "McpCharWork.h"

#include "Containers/Ticker.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "HAL/Runnable.h"
#include "HAL/RunnableThread.h"
#include "Materials/MaterialInterface.h"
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
	std::atomic<bool> bDone{false};
	virtual uint32 Run() override
	{
		Body();
		Body.Reset();
		bDone.store(true, std::memory_order_release);
		return 0;
	}
};

/** One Then, from the call to its answer. Only the game thread touches it (the worker only its own FWorker). */
struct FSlot
{
	FRun Run;
	FWorker Worker;
	TUniquePtr<FRunnableThread> Thread;
	TFunction<void(UEngineWireSubsystem&)> Next;
};

/** The slots in flight, the ticker that answers them, and whether the module is unloading. Game thread only. */
struct FSlots
{
	TMap<uint64, TUniquePtr<FSlot>> Live;
	uint64 NextId = 0;
	bool bDraining = false;
	FTSTicker::FDelegateHandle Ticking;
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

/** The progress the slot's worker left since the last tick, sent to its request's task. */
void SendPosted(const FSlot& Slot)
{
	float Percent = 0.0f;
	FString Text;
	{
		FScopeLock Lock(&Slot.Run.Posted->Lock);
		if (!Slot.Run.Posted->bNew) return;
		Percent = Slot.Run.Posted->Percent;
		Text = MoveTemp(Slot.Run.Posted->Text);
		Slot.Run.Posted->bNew = false;
	}
	if (UEngineWireSubsystem* Owner = Slot.Run.Owner.Get()) Owner->SendProgressUpdate(Slot.Run.RequestId, Percent, Text);
}

/** Game thread, once the slot's worker is done: it is joined, and its Next runs inside the request's brackets, unless
 *  another request's dispatch is open (an engine wait ran this tick) or the editor is unsettled, when it is left for a
 *  later tick; once draining, at once. */
void Finish(uint64 Id)
{
	FSlots& Slots = FSlots::Get();
	TUniquePtr<FSlot>* Found = Slots.Live.Find(Id);
	if (!Found) return;
	UEngineWireSubsystem* Owner = (*Found)->Run.Owner.Get();
	if (Owner && (Owner->IsProcessingAutomationRequest() || Unsettled()) && !Slots.bDraining) return;
	TUniquePtr<FSlot> Done = MoveTemp(*Found);
	Slots.Live.Remove(Id);
	if (Done->Thread) Done->Thread->WaitForCompletion();
	if (!Owner) return; // the bridge is gone (the editor shut down): nothing to answer
	if (Owner->IsProcessingAutomationRequest()) Done->Next(*Owner); // drained inside a dispatch: answered there
	else Owner->RunLatentReply(Done->Run.RequestId, Done->Run.Action, [Owner, Next = MoveTemp(Done->Next)]() { Next(*Owner); });
}

/** The module's ticker: each run's progress sent, each finished run answered. It stops itself once no run is left. */
bool Tick(float)
{
	FSlots& Slots = FSlots::Get();
	TArray<uint64> Ids;
	Slots.Live.GetKeys(Ids);
	for (const uint64 Id : Ids)
	{
		TUniquePtr<FSlot>* Found = Slots.Live.Find(Id); // an earlier answer may have started or ended slots
		if (!Found) continue;
		SendPosted(**Found);
		if ((*Found)->Worker.bDone.load(std::memory_order_acquire)) Finish(Id);
	}
	if (Slots.Live.Num() > 0) return true;
	Slots.Ticking.Reset();
	return false;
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
	Slot->Worker.Body = MoveTemp(Work);
	if (Slots.bDraining) Run.Stop->store(true);
	FSlot& Kept = *Slots.Live.Add(Id, MoveTemp(Slot));
	// Below the game thread, as the engine's background workers are: the editor keeps its frame while a compile runs.
	Kept.Thread.Reset(FRunnableThread::Create(&Kept.Worker, TEXT("McpCharWork"), 0, TPri_BelowNormal));
	if (!Kept.Thread)
	{
		// No thread to be had: nothing was started, and the caller answers.
		Slots.Live.Remove(Id);
		return false;
	}
	if (!Slots.bDraining && !Slots.Ticking.IsValid()) Slots.Ticking = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick));
	return true;
}

void Drain()
{
	FSlots& Slots = FSlots::Get();
	Slots.bDraining = true;
	if (Slots.Ticking.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Slots.Ticking);
		Slots.Ticking.Reset();
	}
	// Every run stopped (its work ends at its next check), joined, and answered here: a stopped run answers CANCELLED.
	// A later stage one of those answers begins starts stopped, and the next pass joins and answers it in turn.
	while (Slots.Live.Num() > 0)
	{
		TArray<uint64> Ids;
		Slots.Live.GetKeys(Ids);
		for (const uint64 Id : Ids) Slots.Live[Id]->Run.Stop->store(true);
		for (const uint64 Id : Ids)
		{
			if (TUniquePtr<FSlot>* Found = Slots.Live.Find(Id); Found && (*Found)->Thread) (*Found)->Thread->WaitForCompletion();
		}
		for (const uint64 Id : Ids) Finish(Id);
	}
}

bool PutMaterials(TArrayView<const FString> Paths, TArray<UMaterialInterface*>& InOut, FString& OutError)
{
	InOut.SetNumZeroed(FMath::Max(InOut.Num(), Paths.Num()));
	for (int32 I = 0; I < Paths.Num(); ++I)
	{
		if (Paths[I].IsEmpty()) continue;
		InOut[I] = Cast<UMaterialInterface>(McpLoadAsset(SanitizeProjectRelativePath(Paths[I])));
		if (!InOut[I])
		{
			OutError = FString::Printf(TEXT("materials[%d]: no material at %s"), I, *Paths[I]);
			return false;
		}
	}
	return true;
}
} // namespace McpCharWork
