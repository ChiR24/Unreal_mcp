// McpTaskStoreDisk.cpp — the task store on disk (McpTaskStore.h SetDirectory): one JSON file per task, and what an
// earlier editor run left there read back at start.
#include "MCP/Tasks/McpTaskStore.h"

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
const TCHAR* StatusName(EMcpTaskStatus Status)
{
	switch (Status)
	{
	case EMcpTaskStatus::Completed: return TEXT("completed");
	case EMcpTaskStatus::Failed: return TEXT("failed");
	case EMcpTaskStatus::Cancelled: return TEXT("cancelled");
	default: return TEXT("working");
	}
}

EMcpTaskStatus StatusFromName(const FString& Name)
{
	if (Name == TEXT("completed")) return EMcpTaskStatus::Completed;
	if (Name == TEXT("failed")) return EMcpTaskStatus::Failed;
	if (Name == TEXT("cancelled")) return EMcpTaskStatus::Cancelled;
	return EMcpTaskStatus::Working;
}

// Task ids are the transport's GUIDs; anything else is never used as a file name.
bool IsFileSafeId(const FString& TaskId)
{
	if (TaskId.IsEmpty() || TaskId.Len() > 64) return false;
	for (const TCHAR C : TaskId)
	{
		if (!FChar::IsAlnum(C) && C != TCHAR('-')) return false;
	}
	return true;
}

FString Serialize(const TSharedPtr<FJsonObject>& Object)
{
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Object.ToSharedRef(), Writer);
	return Text;
}

TSharedPtr<FJsonObject> ObjectOrNull(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
{
	const TSharedPtr<FJsonObject>* Found = nullptr;
	return Json->TryGetObjectField(Field, Found) && Found ? *Found : nullptr;
}
}

FString FMcpTaskStore::LostMessage()
{
	return TEXT("The editor closed while this task was still running, so it did not finish and its result is lost. "
		"Check what it had already changed before you run it again.");
}

FString FMcpTaskStore::FileFor(const FString& TaskId) const
{
	return Directory.IsEmpty() || !IsFileSafeId(TaskId) ? FString() : FPaths::Combine(Directory, TaskId + TEXT(".json"));
}

void FMcpTaskStore::SetDirectory(const FString& InDirectory)
{
	FScopeLock Lock(&Mutex);
	Directory = InDirectory;
	if (Directory.IsEmpty()) return;
	IFileManager::Get().MakeDirectory(*Directory, true);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.json")), true, false);
	TArray<TPair<FString, FTask>> Loaded;
	for (const FString& File : Files)
	{
		const FString Path = FPaths::Combine(Directory, File);
		FString Text;
		TSharedPtr<FJsonObject> Json;
		const FString TaskId = FPaths::GetBaseFilename(File);
		if (!IsFileSafeId(TaskId) || !FFileHelper::LoadFileToString(Text, *Path) ||
			!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) || !Json.IsValid())
		{
			IFileManager::Get().Delete(*Path, false, true, true);
			continue;
		}
		FTask Task;
		Json->TryGetStringField(TEXT("principal"), Task.Principal);
		Json->TryGetStringField(TEXT("label"), Task.Label);
		Json->TryGetStringField(TEXT("statusMessage"), Task.StatusMessage);
		Json->TryGetBoolField(TEXT("cancelRequested"), Task.bCancelRequested);
		FString Status, Created, Updated;
		Json->TryGetStringField(TEXT("status"), Status);
		Json->TryGetStringField(TEXT("createdAt"), Created);
		Json->TryGetStringField(TEXT("lastUpdatedAt"), Updated);
		FDateTime::ParseIso8601(*Created, Task.CreatedAt);
		FDateTime::ParseIso8601(*Updated, Task.UpdatedAt);
		Task.Status = StatusFromName(Status);
		Task.Outcome = ObjectOrNull(Json, TEXT("outcome"));
		Task.ToolResult = ObjectOrNull(Json, TEXT("toolResult"));
		Task.Error = ObjectOrNull(Json, TEXT("error"));
		Loaded.Emplace(TaskId, MoveTemp(Task));
	}
	Loaded.Sort([](const TPair<FString, FTask>& A, const TPair<FString, FTask>& B) { return A.Value.CreatedAt < B.Value.CreatedAt; });
	for (TPair<FString, FTask>& Entry : Loaded)
	{
		FTask& Task = FindOrAddLocked(Entry.Key, Entry.Value.Principal);
		Task = MoveTemp(Entry.Value);
		if (Task.Status == EMcpTaskStatus::Working)
		{
			// The process that ran it is gone: nothing will ever finish it.
			Task.Status = EMcpTaskStatus::Failed;
			Task.StatusMessage = LostMessage();
			Task.Error = MakeShared<FJsonObject>();
			Task.Error->SetNumberField(TEXT("code"), -32603);
			Task.Error->SetStringField(TEXT("message"), Task.StatusMessage);
			Task.UpdatedAt = FDateTime::UtcNow();
			SaveLocked(Entry.Key, Task);
		}
	}
}

void FMcpTaskStore::SaveLocked(const FString& TaskId, const FTask& Task) const
{
	const FString Path = FileFor(TaskId);
	if (Path.IsEmpty()) return;
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("principal"), Task.Principal);
	Json->SetStringField(TEXT("label"), Task.Label);
	Json->SetStringField(TEXT("status"), StatusName(Task.Status));
	Json->SetStringField(TEXT("statusMessage"), Task.StatusMessage);
	Json->SetStringField(TEXT("createdAt"), Task.CreatedAt.ToIso8601());
	Json->SetStringField(TEXT("lastUpdatedAt"), Task.UpdatedAt.ToIso8601());
	Json->SetBoolField(TEXT("cancelRequested"), Task.bCancelRequested);
	if (Task.Error.IsValid()) Json->SetObjectField(TEXT("error"), Task.Error);
	FString Text = Serialize(Json);
	if (Task.ToolResult.IsValid() || Task.Outcome.IsValid())
	{
		if (Task.ToolResult.IsValid()) Json->SetObjectField(TEXT("toolResult"), Task.ToolResult);
		if (Task.Outcome.IsValid()) Json->SetObjectField(TEXT("outcome"), Task.Outcome);
		const FString WithResult = Serialize(Json);
		if (WithResult.Len() <= MaxPersistedChars)
		{
			Text = WithResult;
		}
		else
		{
			// Too large to keep: after a restart the task answers that its result is gone, never an empty success.
			Json->RemoveField(TEXT("toolResult"));
			Json->RemoveField(TEXT("outcome"));
			Json->SetStringField(TEXT("status"), TEXT("failed"));
			TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
			Error->SetNumberField(TEXT("code"), -32603);
			Error->SetStringField(TEXT("message"), TEXT("This task finished, but its result was too large to keep across an editor restart."));
			Json->SetObjectField(TEXT("error"), Error);
			Json->SetStringField(TEXT("statusMessage"), Error->GetStringField(TEXT("message")));
			Text = Serialize(Json);
		}
	}
	FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
