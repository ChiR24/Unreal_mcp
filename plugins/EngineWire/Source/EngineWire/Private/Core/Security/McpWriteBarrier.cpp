#include "Core/Security/McpWriteBarrier.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Safety/McpSafeOperationsEnumUndo.h"

#include "Components/ActorComponent.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Editor/Transactor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace McpWriteBarrier
{
namespace
{
// What one request changed outside its caller's paths, and what undoing its steps has done so far.
struct FRecord
{
	FString RequestId;
	uint64 Serial = 0;       // which request under that id (McpPrequeueGate::RequestSerial)
	TArray<FString> Outside; // the packages judged, by the path they answer to
	TSet<FString> Reached;   // the paths the objects of its undone steps answer to
	int32 Undone = 0;        // its steps undone
	bool bBlocked = false;   // undo stopped at a step it cannot apply safely
};

FString GWatched; // the request being watched now, "" when none
FDelegateHandle GDirtyHandle;
// A request may answer in a later bracket (a latent reply, a script waiting on a step): what it changed is kept until
// its reply goes. One whose reply never came (cancelled, dropped) goes once its request has ended (RecordOf): the records
// are never more than the requests open, and none is pushed out for a newer one, whose reply would then go unrefused.
TArray<FRecord> GRecords;

// The one key a request's record is filed and found by: its id exactly as the bracket and the reply give it, and which
// request under that id is open, so a record never reaches a later request that reuses the id.
FRecord* RecordOf(const FString& RequestId, const bool bFile)
{
	const uint64 Serial = McpPrequeueGate::RequestSerial(RequestId);
	const auto Mine = [&RequestId, Serial](const FRecord& Each)
	{ return Each.Serial == Serial && Each.RequestId.Equals(RequestId, ESearchCase::CaseSensitive); };
	if (FRecord* Found = GRecords.FindByPredicate(Mine); Found || !bFile)
	{
		return Found;
	}
	GRecords.RemoveAll([](const FRecord& Each) { return Each.Serial != McpPrequeueGate::RequestSerial(Each.RequestId); });
	return &GRecords.Add_GetRef(FRecord{RequestId, Serial});
}

bool IsExternal(const FString& PackageName)
{
	return PackageName.Contains(TEXT("/__ExternalActors__/")) || PackageName.Contains(TEXT("/__ExternalObjects__/"));
}

// The path an object answers to: an actor's (and its components') level's map, as the actor finders judge one; an object
// kept in a file of its own beside a level (one file per actor) answers to that level's map too.
FString PathOf(const UObject* Object)
{
	const UActorComponent* Component = Cast<UActorComponent>(Object);
	const AActor* Actor = Component ? Component->GetOwner() : Cast<AActor>(Object);
	const ULevel* Level = Actor ? Actor->GetLevel() : Cast<ULevel>(Object);
	Level = Level ? Level : Object->GetTypedOuter<ULevel>();
	const UPackage* Package = Level ? Level->GetPackage() : Object->GetPackage();
	return Package ? Package->GetName() : FString();
}

FString PathOf(UPackage* Package)
{
	FString Path = Package->GetName();
	if (!IsExternal(Path)) { return Path; }
	ForEachObjectWithPackage(Package, [&Path](UObject* Object)
	{
		Path = PathOf(Object);
		return false; // the first object answers for its file
	}, MCP_GET_OBJECTS_NO_NESTED);
	return Path;
}

// The maps of the levels open in the editor's world.
TArray<FString> OpenLevels()
{
	TArray<FString> Paths;
	const UWorld* World = McpHandlerUtils::GetEditorWorldUnheld();
	for (const ULevel* Level : World ? World->GetLevels() : TArray<ULevel*>())
	{
		if (Level && Level->GetPackage()) { Paths.Add(Level->GetPackage()->GetName()); }
	}
	return Paths;
}

// The engine raises this for every package marked dirty outside a load, an undo or Play, even one already dirty.
void OnPackageDirtied(UPackage* Package, bool /*bWasDirty*/)
{
	// The request runs on the game thread; a package another thread dirties meanwhile is not its doing.
	if (!IsInGameThread() || GWatched.IsEmpty() || !Package || Package == GetTransientPackage() || Package->HasAnyFlags(RF_Transient) ||
		Package->HasAnyPackageFlags(PKG_CompiledIn | PKG_PlayInEditor))
	{
		return;
	}
	// A class's new layout carried to its users (instances reinstanced, dependents recompiled) is the engine's doing
	// for a class the caller may change, as it is when their level is closed: not an edit of theirs.
	if (GIsReinstancing || GCompilingBlueprint)
	{
		return;
	}
	const FString Path = PathOf(Package);
	if (Path.IsEmpty() || McpCapabilityPrincipal::ActiveRequestPermitsPath(Path))
	{
		return;
	}
	// A package under /Temp is scratch (a preview, a probe), unless it is a level open in the editor (one never saved).
	if (Path.StartsWith(TEXT("/Temp/")) && !OpenLevels().Contains(Path))
	{
		return;
	}
	RecordOf(GWatched, true)->Outside.AddUnique(Path);
}

// The paths a step's objects answer to.
TArray<FString> PathsOf(const FTransaction& Step)
{
	TArray<UObject*> Objects;
	Step.GetTransactionObjects(Objects);
	TArray<FString> Paths;
	for (const UObject* Object : Objects)
	{
		if (Object)
		{
			Paths.Add(PathOf(Object));
		}
	}
	return Paths;
}

// Undoes the steps RequestId left in the bracket open now (McpUndoLedger::IsBracketStep), newest first: they lie on top,
// since nothing else closes a step inside its bracket. Undoing past them would undo someone else's change. A step of
// it the bracket already undid (a script's own rollback) counts as undone. Undo stops before a step it cannot apply
// safely (from UE 5.7 one that holds an enum's saved state crashes the editor): that step and those under it stay.
void UndoBracket(const FString& RequestId, FRecord& Record)
{
	UTransBuffer* Trans = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
	if (!Trans || Trans->IsActive())
	{
		return;
	}
	// Read before any undo here: undoing with nothing offered back drops every step undone before it from the buffer.
	for (int32 Index = Trans->GetQueueLength() - Trans->GetUndoCount(); Index < Trans->GetQueueLength(); ++Index)
	{
		const FTransaction* Step = Trans->GetTransaction(Index);
		if (Step && McpUndoLedger::IsBracketStep(Step->GetContext().TransactionId, RequestId))
		{
			Record.Reached.Append(PathsOf(*Step));
			++Record.Undone;
		}
	}
	for (;;)
	{
		const int32 Live = Trans->GetQueueLength() - Trans->GetUndoCount();
		const FTransaction* Top = Live > 0 ? Trans->GetTransaction(Live - 1) : nullptr;
		if (!Top || !McpUndoLedger::IsBracketStep(Top->GetContext().TransactionId, RequestId))
		{
			return;
		}
		if (McpStepRestoresEnum(Top) || McpStepWritesDroppedOverride(Top))
		{
			Record.bBlocked = true;
			return;
		}
		const TArray<FString> Paths = PathsOf(*Top); // read before the undo drops the step
		if (!GEditor->UndoTransaction(false)) // nothing to redo: the change is not offered back
		{
			return;
		}
		Record.Reached.Append(Paths);
		++Record.Undone;
	}
}
} // namespace

FScope::FScope(const FString& RequestId)
{
	if (!IsInGameThread() || !GWatched.IsEmpty() || RequestId.IsEmpty() || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return; // unrestricted, or work inside a request already watched (its own late work, a step of it)
	}
	GWatched = RequestId;
	GDirtyHandle = UPackage::PackageMarkedDirtyEvent.AddStatic(&OnPackageDirtied);
	McpUndoLedger::HoldUntilReturn(); // its reply waits until the handler returns, to be judged with every change
	WithheldBefore = McpHandlerUtils::WorldsWithheld();
	bWatching = true;
}

FScope::~FScope()
{
	if (bWatching)
	{
		UPackage::PackageMarkedDirtyEvent.Remove(GDirtyHandle);
		GDirtyHandle.Reset();
		if (McpHandlerUtils::WorldsWithheld() != WithheldBefore)
		{
			McpPrequeueGate::MarkRequestWithheld(GWatched);
		}
		GWatched.Reset();
	}
}

void SettleBracket(const FString& RequestId)
{
	if (FRecord* Record = IsInGameThread() ? RecordOf(RequestId, false) : nullptr)
	{
		UndoBracket(RequestId, *Record);
	}
}

bool Breached(const FString& RequestId)
{
	return IsInGameThread() && RecordOf(RequestId, false) != nullptr;
}

bool Rollback(const FString& RequestId, FRefuse Refuse)
{
	// Off the game thread (a queue rejection) nothing is read: a request refused before it ran changed nothing.
	FRecord* Found = IsInGameThread() ? RecordOf(RequestId, false) : nullptr;
	if (!Found)
	{
		return false;
	}
	FRecord Record = MoveTemp(*Found);
	GRecords.RemoveAll([Found](const FRecord& Each) { return &Each == Found; });
	UndoBracket(RequestId, Record);
	const bool bAll = !Record.bBlocked && !Record.Outside.ContainsByPredicate([&Record](const FString& Path) { return !Record.Reached.Contains(Path); });
	// Nothing outside the caller's paths is named or counted: not what changed there, nor whether a level open in the
	// editor was among it. Its own undo steps, and whether all of the change went with them.
	FString Message = FString::Printf(TEXT("This call changed content outside the paths this caller may use, so it was refused and "
		"the %d undo step(s) it left were undone."), Record.Undone);
	if (!bAll)
	{
		Message += Record.bBlocked
			? TEXT(" Not all of the change went with them: undo stopped at a step this engine version cannot undo safely (it "
				"holds an enum's saved state), and what that step and those before it changed stays, unsaved; this caller "
				"cannot save it.")
			: TEXT(" Not all of the change went with them: some of it was made without an undo step and stays, unsaved; "
				"this caller cannot save it.");
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("undoneSteps"), Record.Undone);
	Result->SetBoolField(TEXT("fullyUndone"), bAll);
	Refuse(Message, Result, McpAuthorizationCodes::PathNotPermitted);
	return true;
}

namespace
{
// The codes a handler answers when the editor gave it no world, level viewport or Play session: what a withheld world
// looks like to it. Only such a failure is the withholding's doing.
bool IsNoWorldCode(const FString& Code)
{
	static const TCHAR* const NoWorld[] = { TEXT("NO_WORLD"), TEXT("WORLD_NOT_FOUND"), TEXT("WORLD_NOT_AVAILABLE"),
		TEXT("NO_EDITOR_WORLD"), TEXT("EDITOR_WORLD_NOT_AVAILABLE"), TEXT("EDITOR_NOT_AVAILABLE"), TEXT("EDITOR_NOT_READY"),
		TEXT("NO_EDITOR"), TEXT("NO_VIEWPORT"), TEXT("VIEWPORT_NOT_AVAILABLE"), TEXT("NO_LEVEL_VIEWPORT"),
		TEXT("NO_ACTIVE_SESSION"), TEXT("PIE_NOT_RUNNING"), TEXT("NOT_PLAYING"), TEXT("NOT_SIMULATING") };
	for (const TCHAR* Each : NoWorld)
	{
		if (Code.Equals(Each, ESearchCase::CaseSensitive))
		{
			return true;
		}
	}
	return false;
}

// Of those, the codes for no Play session: while one runs, the handler's "no session" is the withholding's doing.
bool IsNoSessionCode(const FString& Code)
{
	return Code == TEXT("NO_ACTIVE_SESSION") || Code == TEXT("PIE_NOT_RUNNING") || Code == TEXT("NOT_PLAYING") || Code == TEXT("NOT_SIMULATING");
}
} // namespace

void ExplainWithheld(bool bSuccess, FString& Message, FString& Code, const TSharedPtr<FJsonObject>& Result)
{
	if (bSuccess)
	{
		if (Result.IsValid())
		{
			McpHandlerUtils::AppendWarning(Result, McpHandlerUtils::WithheldEditorMessage);
		}
	}
	else if (Code != McpAuthorizationCodes::PathNotPermitted)
	{
		// The handler's own words first, ended as a sentence ("No editor world available" was written for an editor with none).
		FString Said = Message.TrimEnd();
		if (!Said.IsEmpty() && !Said.EndsWith(TEXT(".")) && !Said.EndsWith(TEXT("!")) && !Said.EndsWith(TEXT("?")))
		{
			Said += TEXT(".");
		}
		// A Play session runs, so "no session" (or "Play ended") is untrue: the reason alone is said.
		const bool bSessionWithheld = IsNoSessionCode(Code) && McpHandlerUtils::IsPlaySessionRunning();
		Message = Said.IsEmpty() || bSessionWithheld ? FString(McpHandlerUtils::WithheldEditorMessage) : Said + TEXT(" ") + McpHandlerUtils::WithheldEditorMessage;
		// Any other failure (a value the caller sent, content it named, an actor the level was not there to hold) keeps its
		// own code: the withholding may not be why it failed, and the sentence says what the call was not given.
		if (IsNoWorldCode(Code))
		{
			Code = McpAuthorizationCodes::PathNotPermitted;
		}
	}
}
} // namespace McpWriteBarrier
