// Copyright (c) 2025 EngineWire Contributors
//
// The pure part of asset locks: a provider state classed, the report, and the acquire, rollback and release plans.

#include "Locks/McpLocks.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpLocks
{
FString Classify(const FState& State, FString& OutDetail)
{
	OutDetail.Reset();
	if (!State.bKnown)
	{
		OutDetail = TEXT("the provider did not report this file");
		return TEXT("unknown");
	}
	if (State.bConflicted)
	{
		OutDetail = TEXT("a merge or resolve is pending on it");
		return TEXT("conflicted");
	}
	if (State.bCheckedOutOther)
	{
		OutDetail = State.Who.IsEmpty() ? FString(TEXT("checked out or locked by another user")) : FString::Printf(TEXT("held by %s"), *State.Who);
		return TEXT("locked_by_other");
	}
	if (State.bOtherBranch)
	{
		OutDetail = State.Branches.IsEmpty() ? FString(TEXT("checked out or changed on another branch")) : FString::Printf(TEXT("changed on another branch: %s"), *State.Branches);
		return TEXT("other_branch");
	}
	if (State.bControlled && !State.bCurrent && !State.bAdded)
	{
		OutDetail = TEXT("the server has a newer revision: sync before editing, or the edit is made on a stale copy");
		return TEXT("not_at_head");
	}
	if (State.bCheckedOut || State.bAdded || State.bDeleted)
	{
		OutDetail = State.bAdded ? TEXT("marked for add here") : State.bDeleted ? TEXT("marked for delete here") : State.bModified ? TEXT("held here, with changes") : TEXT("held here");
		return TEXT("held");
	}
	if (!State.bControlled)
	{
		OutDetail = State.bOnDisk ? TEXT("on disk, not on the server: nobody else has it") : TEXT("will be created by the edit");
		return TEXT("new");
	}
	if (State.bCanCheckout)
	{
		OutDetail = State.bModified ? TEXT("changed here without a checkout") : FString();
		return TEXT("lockable");
	}
	OutDetail = State.bModified ? TEXT("changed here; the provider takes no locks") : TEXT("the provider takes no locks on it");
	return TEXT("unlockable");
}

bool CheckOutHolds(const FString& Provider)
{
	return Provider != TEXT("Git");
}

bool Blocks(const FString& Class)
{
	return Class == TEXT("locked_by_other") || Class == TEXT("not_at_head") || Class == TEXT("other_branch") || Class == TEXT("conflicted");
}

namespace
{
// With requireLocks, a file no lock can be taken on stops the edit: one the provider cannot lock, one it did not report,
// and a Perforce file of a type without +l, whose checkout does not keep another user from checking it out too.
bool LkStops(const FFile& File, bool bRequireLocks)
{
	const bool bUnlocked = File.Class == TEXT("unlockable") || File.Class == TEXT("unknown") || (!File.bExclusive && File.Class != TEXT("new"));
	return Blocks(File.Class) || (bRequireLocks && bUnlocked);
}

TSharedPtr<FJsonObject> LkRow(const FFile& Each)
{
	TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("file"), Each.File);
	Row->SetStringField(TEXT("package"), Each.Package);
	Row->SetStringField(TEXT("why"), Each.Why);
	Row->SetStringField(TEXT("class"), Each.Class);
	if (!Each.Detail.IsEmpty())
	{
		Row->SetStringField(TEXT("detail"), Each.Detail);
	}
	if (!Each.State.Who.IsEmpty())
	{
		Row->SetStringField(TEXT("who"), Each.State.Who);
	}
	if (!Each.FileType.IsEmpty())
	{
		Row->SetStringField(TEXT("fileType"), Each.FileType);
		Row->SetBoolField(TEXT("exclusive"), Each.bExclusive);
	}
	return Row;
}

void LkNote(TArray<TSharedPtr<FJsonValue>>& Notes, const TCHAR* Check, const TArray<FString>& At, const TCHAR* Text)
{
	if (At.IsEmpty())
	{
		return;
	}
	TSharedPtr<FJsonObject> Note = MakeShared<FJsonObject>();
	Note->SetStringField(TEXT("check"), Check);
	Note->SetNumberField(TEXT("count"), At.Num());
	Note->SetStringField(TEXT("text"), Text);
	TArray<TSharedPtr<FJsonValue>> List;
	for (int32 Index = 0; Index < At.Num() && Index < 20; ++Index)
	{
		List.Add(MakeShared<FJsonValueString>(At[Index]));
	}
	Note->SetArrayField(TEXT("at"), List);
	Notes.Add(MakeShared<FJsonValueObject>(Note));
}
} // namespace

TSharedPtr<FJsonObject> Report(TArray<FFile>& Files, const FString& Provider, const FString& Operation, bool bRequireLocks)
{
	TArray<TSharedPtr<FJsonValue>> Rows, Blockers, Notes;
	TMap<FString, int32> Counts;
	TArray<FString> Shared, Unprotected, Created;
	for (FFile& Each : Files)
	{
		Each.Class = Classify(Each.State, Each.Detail);
		Counts.FindOrAdd(Each.Class)++;
		Rows.Add(MakeShared<FJsonValueObject>(LkRow(Each)));
		if (LkStops(Each, bRequireLocks))
		{
			Blockers.Add(MakeShared<FJsonValueObject>(LkRow(Each)));
		}
		if (!Each.bExclusive)
		{
			Shared.Add(FString::Printf(TEXT("%s (%s)"), *Each.File, *Each.FileType));
		}
		if (!bRequireLocks && (Each.Class == TEXT("unlockable") || Each.Class == TEXT("unknown")))
		{
			Unprotected.Add(Each.File);
		}
		if (Each.Class == TEXT("new"))
		{
			Created.Add(Each.File);
		}
	}
	LkNote(Notes, TEXT("not_exclusive"), Shared, TEXT("Perforce file types without +l: a checkout here does not stop another user checking the file out too, and binary assets cannot be merged. Add the types to the typemap with +l (binary+l for .uasset and .umap)."));
	LkNote(Notes, TEXT("unprotected"), Unprotected, TEXT("Files the provider cannot lock: nothing stops another user editing them at the same time."));
	LkNote(Notes, TEXT("new_files"), Created, TEXT("Files not on the server yet: nobody else has them; they are added when the edit is submitted."));
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetStringField(TEXT("verdict"), Blockers.IsEmpty() ? TEXT("free") : TEXT("blocked"));
	Result->SetStringField(TEXT("provider"), Provider);
	Result->SetStringField(TEXT("operation"), Operation);
	Result->SetBoolField(TEXT("requireLocks"), bRequireLocks);
	Result->SetArrayField(TEXT("files"), Rows);
	Result->SetArrayField(TEXT("blockers"), Blockers);
	Result->SetArrayField(TEXT("notes"), Notes);
	TSharedPtr<FJsonObject> ByClass = MakeShared<FJsonObject>();
	for (const TPair<FString, int32>& Each : Counts)
	{
		ByClass->SetNumberField(Each.Key, Each.Value);
	}
	Result->SetObjectField(TEXT("counts"), ByClass);
	return Result;
}

TArray<int32> AcquirePlan(const TArray<FFile>& Files, bool bRequireLocks, bool& OutBlocked)
{
	OutBlocked = false;
	TArray<int32> Out;
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		OutBlocked |= LkStops(Files[Index], bRequireLocks);
		if (Files[Index].Class == TEXT("lockable"))
		{
			Out.Add(Index);
		}
	}
	if (OutBlocked)
	{
		Out.Reset();
	}
	return Out;
}

TArray<int32> RollbackPlan(const TArray<FFile>& Before, const TArray<FFile>& After, const TArray<int32>& Asked)
{
	bool bAllHeld = true;
	for (const int32 Index : Asked)
	{
		bAllHeld &= After.IsValidIndex(Index) && After[Index].Class == TEXT("held");
	}
	TArray<int32> Out;
	if (bAllHeld)
	{
		return Out;
	}
	for (const int32 Index : Asked)
	{
		// Only what this call took: a file was lockable before it, so it was not held by anyone here.
		if (After.IsValidIndex(Index) && After[Index].Class == TEXT("held") && Before[Index].Class == TEXT("lockable"))
		{
			Out.Add(Index);
		}
	}
	return Out;
}

TArray<int32> ReleasePlan(const TArray<FFile>& Files, TArray<int32>& OutKept)
{
	TArray<int32> Out;
	OutKept.Reset();
	for (int32 Index = 0; Index < Files.Num(); ++Index)
	{
		const FState& State = Files[Index].State;
		if (Files[Index].Class != TEXT("held"))
		{
			continue;
		}
		(State.bModified || State.bAdded || State.bDeleted ? OutKept : Out).Add(Index);
	}
	return Out;
}
} // namespace McpLocks
