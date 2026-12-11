#include "Core/Security/McpWriteBarrier.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpUndoLedger.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/McpCapabilityPrincipal.h"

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
// What one request changed outside its caller's paths: the packages judged, by the path they answer to.
struct FBreach
{
	FString RequestId;
	TArray<FString> Outside;
};

FString GWatched; // the request being watched now, "" when none
FDelegateHandle GDirtyHandle;
// A request may answer in a later bracket (a latent reply, a script waiting on a step): what it changed is kept until
// its reply goes. One whose reply never came (cancelled) is dropped once this many wait behind it.
TArray<FBreach> GBreaches;
TArray<FString> GWithheld; // requests not given the open level or the editor's windows, until their reply goes
constexpr int32 MaxKept = 64;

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
	if (!IsExternal(Package->GetName()))
	{
		return Package->GetName();
	}
	FString Path = Package->GetName();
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
		if (Level && Level->GetPackage())
		{
			Paths.Add(Level->GetPackage()->GetName());
		}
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
	FBreach* Breach = GBreaches.FindByPredicate([](const FBreach& Each) { return Each.RequestId == GWatched; });
	if (!Breach)
	{
		if (GBreaches.Num() >= MaxKept)
		{
			GBreaches.RemoveAt(0);
		}
		Breach = &GBreaches.Add_GetRef(FBreach{GWatched, {}});
	}
	Breach->Outside.AddUnique(Path);
}

// Undoes the live steps on top of the buffer that RequestId left, newest first, and adds the paths their objects answer
// to. Stops at the first step it did not make: undoing past one would undo someone else's change.
int32 UndoStepsOf(const FString& RequestId, TSet<FString>& OutReached)
{
	UTransBuffer* Trans = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr;
	int32 Undone = 0;
	while (Trans && !Trans->IsActive())
	{
		const int32 Live = Trans->GetQueueLength() - Trans->GetUndoCount();
		const FTransaction* Top = Live > 0 ? Trans->GetTransaction(Live - 1) : nullptr;
		if (!Top || !McpUndoLedger::IsStepOf(Top->GetContext().TransactionId, RequestId))
		{
			break;
		}
		TArray<UObject*> Objects;
		Top->GetTransactionObjects(Objects);
		for (const UObject* Object : Objects)
		{
			if (Object)
			{
				OutReached.Add(PathOf(Object));
			}
		}
		if (!GEditor->UndoTransaction(false)) // nothing to redo: the change is not offered back
		{
			break;
		}
		++Undone;
	}
	return Undone;
}
} // namespace

FScope::FScope(const FString& RequestId)
{
	if (!GWatched.IsEmpty() || RequestId.IsEmpty() || !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
	{
		return; // unrestricted, or a step inside a request already watched
	}
	// A script step answering in a bracket of its own (<RequestId>#step<n>) is kept for its script, whose reply undoes it.
	const int32 Step = RequestId.Find(TEXT("#step"), ESearchCase::CaseSensitive);
	GWatched = Step == INDEX_NONE ? RequestId : RequestId.Left(Step);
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
			GWithheld.AddUnique(GWatched);
			if (GWithheld.Num() > MaxKept)
			{
				GWithheld.RemoveAt(0);
			}
		}
		GWatched.Reset();
	}
}

bool Rollback(const FString& RequestId, FRefuse Refuse)
{
	const int32 At = GBreaches.IndexOfByPredicate([&RequestId](const FBreach& Each) { return Each.RequestId == RequestId; });
	if (At == INDEX_NONE)
	{
		return false;
	}
	const TArray<FString> Outside = MoveTemp(GBreaches[At].Outside);
	GBreaches.RemoveAt(At);
	TSet<FString> Reached;
	const int32 Undone = UndoStepsOf(RequestId, Reached);
	const TArray<FString> Open = OpenLevels();
	const bool bOpenLevel = Outside.ContainsByPredicate([&Open](const FString& Path) { return Open.Contains(Path); });
	const int32 Kept = Outside.FilterByPredicate([&Reached](const FString& Path) { return !Reached.Contains(Path); }).Num();
	// Where, without naming another team's content: the caller may not see what lies outside its paths.
	const int32 Others = Outside.Num() - (bOpenLevel ? 1 : 0);
	const FString Where = bOpenLevel
		? (Others > 0 ? FString::Printf(TEXT("the level open in the editor and %d other package(s)"), Others) : FString(TEXT("the level open in the editor")))
		: FString::Printf(TEXT("%d package(s)"), Outside.Num());
	FString Message = FString::Printf(TEXT("This call changed content outside the paths this caller may use (%s), so it was "
		"refused and the %d undo step(s) it left were undone."), *Where, Undone);
	if (Kept > 0)
	{
		Message += FString::Printf(TEXT(" %d of those package(s) changed without an undo step and keep the change, unsaved; "
			"this caller cannot save them."), Kept);
	}
	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetNumberField(TEXT("outsideChanges"), Outside.Num());
	Result->SetBoolField(TEXT("openLevelOutside"), bOpenLevel);
	Result->SetNumberField(TEXT("undoneSteps"), Undone);
	Result->SetNumberField(TEXT("notUndone"), Kept);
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
} // namespace

bool ExplainWithheld(const FString& RequestId, bool bSuccess, FString& Message, FString& Code, const TSharedPtr<FJsonObject>& Result)
{
	if (GWithheld.Remove(RequestId) == 0)
	{
		return false;
	}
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
		Message = Said.IsEmpty() ? FString(McpHandlerUtils::WithheldEditorMessage) : Said + TEXT(" ") + McpHandlerUtils::WithheldEditorMessage;
		// Any other failure (a value the caller sent, content it named, an actor the level was not there to hold) keeps its
		// own code: the withholding may not be why it failed, and the sentence says what the call was not given.
		if (IsNoWorldCode(Code))
		{
			Code = McpAuthorizationCodes::PathNotPermitted;
		}
	}
	return true;
}
} // namespace McpWriteBarrier
