// McpTaskStore.cpp — which tasks the store keeps, for whom, and how each ends; McpTaskStoreDisk.cpp keeps them on disk.
#include "MCP/Tasks/McpTaskStore.h"

#include "HAL/FileManager.h"
#include "Misc/ScopeLock.h"

FMcpTaskStore::FTask& FMcpTaskStore::FindOrAddLocked(const FString& TaskId, const FString& Principal)
{
	if (FTask* Found = Entries.Find(TaskId))
	{
		return *Found;
	}
	MakeRoomLocked(Principal);
	Order.Add(TaskId);
	FTask& Added = Entries.Add(TaskId);
	Added.Principal = Principal;
	return Added;
}

void FMcpTaskStore::MakeRoomLocked(const FString& Principal)
{
	int32 Kept = 0;
	for (const TPair<FString, FTask>& Entry : Entries)
	{
		if (Entry.Value.Principal.Equals(Principal, ESearchCase::CaseSensitive))
		{
			++Kept;
		}
	}
	// Oldest first, and only ended tasks: a working task's end must still find it, so it is never dropped.
	for (int32 Index = 0; Index < Order.Num() && Kept >= MaxKept;)
	{
		const FTask* Entry = Entries.Find(Order[Index]);
		if (Entry == nullptr || !Entry->IsTerminal() || !Entry->Principal.Equals(Principal, ESearchCase::CaseSensitive))
		{
			++Index;
			continue;
		}
		const FString Evicted = FileFor(Order[Index]);
		if (!Evicted.IsEmpty())
		{
			IFileManager::Get().Delete(*Evicted, false, true, true);
		}
		Entries.Remove(Order[Index]);
		Order.RemoveAt(Index);
		--Kept;
	}
}

void FMcpTaskStore::NoteRunning(const FString& TaskId, const FString& Principal, const FString& Label, const FDateTime& CreatedAt)
{
	FScopeLock Lock(&Mutex);
	FTask& Task = FindOrAddLocked(TaskId, Principal);
	Task.Principal = Principal;
	Task.Label = Label;
	Task.CreatedAt = CreatedAt;
	Task.UpdatedAt = FDateTime::UtcNow();
	SaveLocked(TaskId, Task);
}

void FMcpTaskStore::NoteDone(const FString& TaskId, const FString& Principal, const TSharedPtr<FJsonObject>& Outcome,
	const TSharedPtr<FJsonObject>& ToolResult)
{
	FScopeLock Lock(&Mutex);
	FTask* Task = &FindOrAddLocked(TaskId, Principal);
	if (Task->IsTerminal() && Task->Status != EMcpTaskStatus::Cancelled)
	{
		return;
	}
	Task->Outcome = Outcome;
	Task->ToolResult = ToolResult;
	if (Task->Status == EMcpTaskStatus::Working)
	{
		Task->Status = EMcpTaskStatus::Completed;
		Task->StatusMessage.Reset();
	}
	Task->UpdatedAt = FDateTime::UtcNow();
	SaveLocked(TaskId, *Task);
}

bool FMcpTaskStore::NoteCancelled(const FString& TaskId, const FString& Message)
{
	FScopeLock Lock(&Mutex);
	FTask* Task = Entries.Find(TaskId);
	if (Task == nullptr || Task->IsTerminal())
	{
		return false;
	}
	Task->Status = EMcpTaskStatus::Cancelled;
	Task->StatusMessage = Message;
	Task->UpdatedAt = FDateTime::UtcNow();
	SaveLocked(TaskId, *Task);
	return true;
}

void FMcpTaskStore::NoteCancelRequested(const FString& TaskId)
{
	FScopeLock Lock(&Mutex);
	FTask* Task = Entries.Find(TaskId);
	if (Task != nullptr && !Task->IsTerminal() && !Task->bCancelRequested)
	{
		Task->bCancelRequested = true;
		Task->UpdatedAt = FDateTime::UtcNow();
		SaveLocked(TaskId, *Task);
	}
}

bool FMcpTaskStore::Find(const FString& TaskId, const FString& Principal, FTask& OutTask) const
{
	FScopeLock Lock(&Mutex);
	const FTask* Entry = Entries.Find(TaskId);
	// Case-sensitive: FString's != ignores case, which would let one principal read another's task.
	if (Entry == nullptr || !Entry->Principal.Equals(Principal, ESearchCase::CaseSensitive))
	{
		return false;
	}
	OutTask = *Entry;
	return true;
}

TArray<TPair<FString, FMcpTaskStore::FTask>> FMcpTaskStore::List(const FString& Principal) const
{
	FScopeLock Lock(&Mutex);
	TArray<TPair<FString, FTask>> Out;
	for (int32 Index = Order.Num() - 1; Index >= 0; --Index)
	{
		const FTask* Entry = Entries.Find(Order[Index]);
		if (Entry != nullptr && Entry->Principal.Equals(Principal, ESearchCase::CaseSensitive))
		{
			Out.Emplace(Order[Index], *Entry);
		}
	}
	return Out;
}
