// Copyright (c) 2025 EngineWire Contributors
//
// verify_asset_locks reads who holds the files an edit saves; acquire_asset_locks takes them all or none (two-phase,
// rolled back when the provider does not give every one); release_asset_locks gives back the held ones left unchanged.

#include "Locks/McpLocks.h"

#include "Algo/Count.h"
#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "UObject/Package.h"

namespace McpLocks
{
namespace
{
struct FLkAsk
{
	FString Operation;
	bool bRequireLocks = true;
	TArray<FFile> Files;
	FString Provider, TypeError;
};

// The ask read and its files' states read; false when it was refused (the error already sent).
bool LkPrepare(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FMcpBridgeWebSocket>& Socket, FLkAsk& Out)
{
	const TArray<FString> Assets = McpGetStringListField(Payload, TEXT("assetPaths"), TEXT("assetPath"));
	const TArray<FString> Actors = McpGetStringListField(Payload, TEXT("actors"), TEXT("actorName"));
	Out.Operation = GetJsonStringField(Payload, TEXT("operation"), TEXT("edit")).ToLower();
	Out.bRequireLocks = GetJsonBoolField(Payload, TEXT("requireLocks"), true);
	if (Assets.IsEmpty() && Actors.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Name the assets (assetPaths) or the editor level's actors (actors) the edit touches."), TEXT("INVALID_ARGUMENT"));
		return false;
	}
	if (Out.Operation != TEXT("edit") && Out.Operation != TEXT("rename") && Out.Operation != TEXT("delete"))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("operation is edit, rename or delete, not '%s'."), *Out.Operation), TEXT("INVALID_ARGUMENT"));
		return false;
	}
	TArray<FString> Unknown, Refused;
	Out.Files = Closure(Assets, Actors, Out.Operation, Unknown, Refused);
	if (!Unknown.IsEmpty())
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No asset or editor level actor named %s."), *FString::Join(Unknown, TEXT(", "))), TEXT("ASSET_NOT_FOUND"));
		return false;
	}
	if (!Refused.IsEmpty())
	{
		// Counted, not named: the names are of content this caller may not see.
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The edit also saves %d package(s) outside the paths this caller may change."), Refused.Num()), TEXT("PATH_NOT_PERMITTED"));
		return false;
	}
	if (!ReadStates(Out.Files, Out.Provider))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("Source control is off or not connected: turn it on with manage_asset source_control (sourceControlOp enable) and a provider (Perforce, Subversion, Git)."), TEXT("SOURCE_CONTROL_DISABLED"));
		return false;
	}
	return true;
}

TArray<FFile> LkReread(const FLkAsk& Ask);

// Then, with Perforce's file types read where the provider is Perforce: p4 runs on a worker thread (each command under
// its time limit), so a server that does not answer never stalls the editor, and Then runs back on the game thread as
// the request's latent reply. Elsewhere Then runs at once.
void LkWithTypes(UEngineWireSubsystem& Bridge, const FString& RequestId, const TCHAR* Action, FLkAsk Ask, TFunction<void(UEngineWireSubsystem&, FLkAsk&)> Then)
{
	if (Ask.Provider != TEXT("Perforce"))
	{
		Then(Bridge, Ask);
		return;
	}
	const TSharedRef<FLkAsk> Shared = MakeShared<FLkAsk>(MoveTemp(Ask));
	const FString Connection = PerforceConnection();
	const FString Name = Action;
	TWeakObjectPtr<UEngineWireSubsystem> Owner(&Bridge);
	Async(EAsyncExecution::Thread, [Shared, Connection, Owner, RequestId, Name, Then = MoveTemp(Then)]()
	{
		ReadPerforceTypes(Shared->Files, Connection, Shared->TypeError);
		AsyncTask(ENamedThreads::GameThread, [Shared, Owner, RequestId, Name, Then]()
		{
			if (UEngineWireSubsystem* Self = Owner.Get())
			{
				// The p4 commands can take a while: the plan is made from the states as they stand now.
				Shared->Files = LkReread(*Shared);
				Self->RunLatentReply(RequestId, Name, [Self, Then, Shared]() { Then(*Self, *Shared); });
			}
		});
	});
}

TSharedPtr<FJsonObject> LkReport(FLkAsk& Ask)
{
	const TSharedPtr<FJsonObject> Result = Report(Ask.Files, Ask.Provider, Ask.Operation, Ask.bRequireLocks);
	if (!Ask.TypeError.IsEmpty())
	{
		Result->SetStringField(TEXT("fileTypesUnread"), Ask.TypeError);
	}
	return Result;
}

TArray<TSharedPtr<FJsonValue>> LkList(const TArray<FFile>& Files, const TArray<int32>& Which)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const int32 Index : Which)
	{
		Out.Add(MakeShared<FJsonValueString>(Files[Index].File));
	}
	return Out;
}

// The states read again after a provider operation, keeping each file's Perforce type.
TArray<FFile> LkReread(const FLkAsk& Ask)
{
	TArray<FFile> After = Ask.Files;
	FString Provider;
	if (!ReadStates(After, Provider) || Provider != Ask.Provider) for (FFile& File : After) File.State = FState();
	for (FFile& Each : After)
	{
		Each.Class = Classify(Each.State, Each.Detail);
	}
	return After;
}
} // namespace

bool HandleVerifyAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FLkAsk Prepared;
	if (!LkPrepare(Bridge, RequestId, Payload, Socket, Prepared))
	{
		return true;
	}
	LkWithTypes(Bridge, RequestId, TEXT("manage_asset verify_asset_locks"), MoveTemp(Prepared), [RequestId, Socket](UEngineWireSubsystem& Self, FLkAsk& Ask)
	{
		const TSharedPtr<FJsonObject> Result = LkReport(Ask);
		Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d files the %s saves, through %s: %s."), Ask.Files.Num(), *Ask.Operation, *Ask.Provider,
			*Result->GetStringField(TEXT("verdict"))), Result);
	});
	return true;
}

bool HandleAcquireAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FLkAsk Prepared;
	if (!LkPrepare(Bridge, RequestId, Payload, Socket, Prepared))
	{
		return true;
	}
	LkWithTypes(Bridge, RequestId, TEXT("manage_asset acquire_asset_locks"), MoveTemp(Prepared), [RequestId, Socket](UEngineWireSubsystem& Self, FLkAsk& Ask)
	{
		const TSharedPtr<FJsonObject> Result = LkReport(Ask);
		bool bBlocked = false;
		const TArray<int32> Plan = AcquirePlan(Ask.Files, Ask.bRequireLocks, bBlocked);
		if (bBlocked)
		{
			Result->SetArrayField(TEXT("acquired"), {});
			Self.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Nothing taken: %d of the %d files are blocked (see blockers)."),
				Result->GetArrayField(TEXT("blockers")).Num(), Ask.Files.Num()), Result, TEXT("LOCKS_BLOCKED"));
			return;
		}
		const bool bRan = RunOnFiles(Ask.Files, Plan, true);
		const TArray<FFile> After = LkReread(Ask);
		const TArray<int32> Undo = RollbackPlan(Ask.Files, After, Plan);
		TArray<int32> Missed;
		for (const int32 Index : Plan)
		{
			if (After[Index].Class != TEXT("held"))
			{
				Missed.Add(Index);
			}
		}
		if (!Missed.IsEmpty())
		{
            // Never run a content-reverting operation on a locally modified file, even if a backup could be made.
            TArray<int32> Safe, Kept, Returned;
            for (int32 Index : Undo)
            {
                const FFile& File = After[Index];
                const UPackage* Loaded = File.Package.IsEmpty() ? nullptr : FindPackage(nullptr, *File.Package);
                (MayRevertCheckout(Ask.Files[Index], File) && !(Loaded && Loaded->IsDirty()) ? Safe : Kept).Add(Index);
            }
            RunOnFiles(After, Safe, false);
            const TArray<FFile> Current = LkReread(Ask);
            for (int32 Index : Safe) (Current[Index].Class == TEXT("lockable") ? Returned : Kept).Add(Index);
            Result->SetArrayField(TEXT("acquired"), LkList(After, Kept));
            Result->SetArrayField(TEXT("failed"), LkList(After, Missed));
            Result->SetArrayField(TEXT("rolledBack"), LkList(After, Returned));
            Self.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Checkout incomplete%s: %d returned, %d retained or unverified. Check provider status before retrying."),
                bRan ? TEXT("") : TEXT(" (provider failure)"), Returned.Num(), Kept.Num()), Result, TEXT("LOCK_ACQUIRE_FAILED"));
			return;
		}
		int32 Already = 0;
		for (const FFile& Each : Ask.Files)
		{
			Already += Each.Class == TEXT("held") ? 1 : 0;
		}
		// The answer shows the files as they stand now: the ones taken are held.
		Ask.Files = After;
		const TSharedPtr<FJsonObject> Taken = LkReport(Ask);
		Taken->SetArrayField(TEXT("acquired"), LkList(After, Plan));
		const int32 Shared = Algo::CountIf(Plan, [&After](const int32 Index) { return !After[Index].bExclusive; });
		Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d files taken through %s (%d were held already%s); the %s may go ahead."), Plan.Num(), *Ask.Provider,
			Already, Shared ? *FString::Printf(TEXT("; %d of a type without +l, which another user can still check out"), Shared) : TEXT(""), *Ask.Operation), Taken);
	});
	return true;
}

bool HandleReleaseAssetLocks(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	FLkAsk Prepared;
	if (!LkPrepare(Bridge, RequestId, Payload, Socket, Prepared))
	{
		return true;
	}
	LkWithTypes(Bridge, RequestId, TEXT("manage_asset release_asset_locks"), MoveTemp(Prepared), [RequestId, Socket](UEngineWireSubsystem& Self, FLkAsk& Ask)
	{
		// A package with edits not saved yet is changed too: given back, its next save would need a new checkout.
		for (FFile& Each : Ask.Files)
		{
			const UPackage* Loaded = Each.Package.IsEmpty() ? nullptr : FindPackage(nullptr, *Each.Package);
			Each.State.bModified |= Loaded && Loaded->IsDirty();
		}
		LkReport(Ask);
		TArray<int32> Kept;
		const TArray<int32> Give = ReleasePlan(Ask.Files, Kept);
		const bool bRan = RunOnFiles(Ask.Files, Give, false);
		const TArray<FFile> After = LkReread(Ask);
		Ask.Files = After;
		const TSharedPtr<FJsonObject> Result = LkReport(Ask);
		TArray<int32> Stuck;
		for (const int32 Index : Give)
		{
			if (After[Index].Class != TEXT("lockable"))
			{
				Stuck.Add(Index);
			}
		}
		Result->SetArrayField(TEXT("released"), LkList(After, Give.FilterByPredicate([&Stuck](int32 Index) { return !Stuck.Contains(Index); })));
		Result->SetArrayField(TEXT("kept"), LkList(After, Kept));
		Result->SetArrayField(TEXT("stillHeld"), LkList(After, Stuck));
		const bool bOk = bRan && Stuck.IsEmpty();
		Self.SendAutomationResponse(Socket, RequestId, bOk, FString::Printf(TEXT("%d files given back, %d with changes kept held."), Give.Num() - Stuck.Num(), Kept.Num()), Result,
			bOk ? FString() : TEXT("RELEASE_FAILED"));
	});
	return true;
}
} // namespace McpLocks
