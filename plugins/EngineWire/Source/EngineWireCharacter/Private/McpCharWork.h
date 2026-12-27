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
// work cannot be stopped. Before it reads its inputs a run takes its part of the memory the runs share (Need), and is
// refused rather than made to wait while holding them.

#include "CoreMinimal.h"
#include "Core/Compatibility/McpStaticMeshCompat.h"
#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialDynamic.h"
#include "Engine/StaticMesh.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformMemory.h"
#include "McpSpatialCore.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <atomic>

class FMcpBridgeWebSocket;
class UMaterialInterface;

namespace McpCharWork
{
/** The latest progress a worker reached, kept until the game thread sends it. */
struct FPosted
{
	FCriticalSection Lock;
	float Percent = 0.0f;
	FString Text;
	bool bNew = false;
};

/** One request's run: the bridge that answers it and the stop flag its cancel sets. A copy may cross threads; Owner is
 *  only resolved on the game thread. */
struct FRun
{
	TWeakObjectPtr<UEngineWireSubsystem> Owner;
	FString RequestId;
	FString Action;
	TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> Stop = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	TSharedRef<std::atomic<float>, ESPMode::ThreadSafe> Reached = MakeShared<std::atomic<float>, ESPMode::ThreadSafe>(0.0f); // the last progress sent
	TSharedRef<FPosted, ESPMode::ThreadSafe> Posted = MakeShared<FPosted, ESPMode::ThreadSafe>();

	/** Whether the caller cancelled the request, from any thread. */
	bool Stopped() const { return Stop->load(std::memory_order_relaxed); }
	/** The flag itself, for the loops of the work. */
	const std::atomic<bool>* Flag() const { return &Stop.Get(); }
	/** Progress for the request's task, from any thread: sent at once on the game thread, else kept for the game thread
	 *  to send on its next tick (nothing of this module is queued on it, so a drain never has to run its queue). */
	void Progress(float Percent, const FString& Text) const
	{
		Reached->store(Percent, std::memory_order_relaxed);
		if (IsInGameThread())
		{
			// A worker's older progress still kept would otherwise be sent after this newer one on the next tick.
			{
				FScopeLock Lock(&Posted->Lock);
				Posted->bNew = false;
			}
			if (UEngineWireSubsystem* Bridge = Owner.Get()) Bridge->SendProgressUpdate(RequestId, Percent, Text);
			return;
		}
		FScopeLock Lock(&Posted->Lock);
		Posted->Percent = Percent;
		Posted->Text = Text;
		Posted->bNew = true;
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
	/** The bytes shared: 0 for half the physical memory (the editor's share, Get), or a share of its own (a test's). */
	int64 Capacity = 0;
	static FShare& Get()
	{
		static FShare Share;
		return Share;
	}
	int64 Cap() const { return Capacity > 0 ? Capacity : int64(FPlatformMemory::GetStats().TotalPhysical / 2); }
};

/** A run's part of a share (the editor's unless set before its first Need): kept in its workspace from before it reads
 *  its inputs until it has answered, across its stages, and given back as the workspace goes. */
struct FHold
{
	int64 Bytes = 0;
	FShare* Share = &FShare::Get();
	~FHold()
	{
		FScopeLock Lock(&Share->Lock);
		Share->Held -= Bytes;
	}
};
using FHoldRef = TSharedRef<FHold, ESPMode::ThreadSafe>;

/** Before a run reads or allocates what it will hold (on the game thread, or on its worker for a stage it can only
 *  size there): its part set to Bytes in all. Never waits: raised only when it fits beside what the other runs hold now
 *  (a run the others leave the share to always fits), else false with the refusal (MEMORY_BUSY, nothing read or
 *  written) and the part as it was. Lowered always. */
inline bool Need(const FHoldRef& Hold, int64 Bytes, const TCHAR* What, FString& OutError, FString& OutCode)
{
	FShare& Share = *Hold->Share;
	FScopeLock Lock(&Share.Lock);
	const int64 Others = Share.Held - Hold->Bytes;
	if (Bytes > Hold->Bytes && Others > 0 && Others + Bytes > Share.Cap())
	{
		OutError = FString::Printf(TEXT("%s needs about %.2f GB, and the compiles running now hold %.2f GB of the %.2f GB they share: run it again once they have answered. Nothing was written."),
			What, double(Bytes) / double(1 << 30), double(Others) / double(1 << 30), double(Share.Cap()) / double(1 << 30));
		OutCode = TEXT("MEMORY_BUSY");
		return false;
	}
	Share.Held += Bytes - Hold->Bytes;
	Hold->Bytes = Bytes;
	return true;
}

/** What a mesh read into plain data holds, by its arrays as allocated. */
inline int64 MeshBytes(const McpSpatial::FMesh& Mesh)
{
	return int64(Mesh.Positions.GetAllocatedSize() + Mesh.Indices.GetAllocatedSize() + Mesh.CornerProps.GetAllocatedSize() + Mesh.TriGroups.GetAllocatedSize());
}

/** The triangles reading a static mesh into plain data copies, before it is read: those of the source model the read
 *  takes (the hi-res source a Nanite mesh may keep, else source LOD 0), as the engine counted them when that model was
 *  last committed; the render data's LOD 0 where no count was kept. */
inline int64 MeshReadTriangles(const UStaticMesh* Mesh)
{
	if (!Mesh) return 0;
#if WITH_EDITOR
	const uint32 Count = McpStaticMeshReadSourceTriangles(*Mesh);
	if (Count != MAX_uint32) return int64(Count);
#endif
	return FMath::Max(0, Mesh->GetNumTriangles(0));
}

/** What reading a static mesh into plain data will hold, before it is read (MeshReadTriangles): positions, indices and
 *  groups, every corner's normal, colour and UVs as doubles (McpSpatialMeshes's layout), and while it is converted the
 *  engine's editable copy it converts from (about 192 bytes a triangle for the mesh and its normals, 48 more for each UV
 *  layer), freed once converted. A first estimate, checked against MeshBytes once read. */
inline int64 MeshReadBytes(const UStaticMesh* Mesh)
{
	if (!Mesh) return 0;
	const int64 Triangles = MeshReadTriangles(Mesh);
	const int32 Layers = FMath::Clamp(const_cast<UStaticMesh*>(Mesh)->GetNumUVChannels(0), 0, McpSpatialMeshes::MaxUvLayers); // not const before UE5.1
	return Triangles * (3 * 24 + 12 + 4 + 3 * 8 * int64(McpSpatialMeshes::PropsFor(Layers)) + 192 + 48 * int64(Layers));
}

/** Game thread: Work on a worker thread of its own, then Next on the game thread inside the request's brackets, on the
 *  first tick after Work ends at which no package is being saved or loaded and the garbage collector is not running.
 *  Work touches no object; Next stays on the game thread (it may hold objects) and does not run once the bridge is gone
 *  (the editor shut down meanwhile). The module keeps both until they end (Drain). False, with nothing started, when no
 *  thread can be had: the caller answers (WORKER_UNAVAILABLE). The memory both hold is the run's part, taken before
 *  (Need). */
bool Then(const FRun& Run, TFunction<void()> Work, TFunction<void(UEngineWireSubsystem&)> Next);

/** The answer to a run whose worker could not be started. */
inline const TCHAR* NoWorker() { return TEXT("no worker thread could be started for it"); }

/** Module shutdown, on the game thread (also from inside a game-thread task, as a hot reload runs it): every run
 *  stopped, its worker joined and each completion still to come answered at once (a stopped run answers CANCELLED,
 *  having written nothing), so no code of the module runs after it unloads. It never runs the game thread's queue. */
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

/** The error answer of a run whose work failed, whose output was refused or whose worker did not start, on the game
 *  thread: CANCELLED when the caller's cancel was accepted first (the transport has told them it stopped), saying
 *  WhenCancelled (what was written before the run and stays, when anything was), else the error, closed under the same lock
 *  the transport accepts a cancel under, so none is accepted after. */
inline void Refused(UEngineWireSubsystem& Self, const FRun& Run, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& Why, const FString& Code,
	const FString& WhenCancelled = FString(TEXT("nothing was written.")))
{
	if (!Commit(Self, Run)) return Cancelled(Self, Run, Socket, WhenCancelled);
	Failed(Self, Run, Socket, Why, Code);
}

/** Game thread: the materials at Paths put into the slots of InOut, in order (an empty path leaves its slot as it is, and
 *  there are more slots where there are more paths). False with OutError where one is not there. */
bool PutMaterials(TArrayView<const FString> Paths, TArray<UMaterialInterface*>& InOut, FString& OutError);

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

/** Whether the asset at OutputPackage is now one of the objects a compile read (Sources), wherever each was when it was
 *  read: one renamed or moved to the output path while the work ran is never replaced by what is made from it
 *  (INVALID_ARGUMENT). Game thread. */
inline bool NowReadsFrom(const FString& OutputPackage, TArrayView<const TWeakObjectPtr<UObject>> Sources, FString& OutError, FString& OutCode)
{
	const UPackage* Output = FindPackage(nullptr, *OutputPackage);
	for (const TWeakObjectPtr<UObject>& Source : Sources)
	{
		const UObject* Object = Source.Get();
		if (Output && Object && Object->GetOutermost() == Output)
		{
			OutError = FString::Printf(TEXT("%s is now the asset this compile reads from (it was renamed or moved there); give another output path. Nothing was changed."), *OutputPackage);
			OutCode = TEXT("INVALID_ARGUMENT");
			return true;
		}
	}
	return false;
}
} // namespace McpCharWork
