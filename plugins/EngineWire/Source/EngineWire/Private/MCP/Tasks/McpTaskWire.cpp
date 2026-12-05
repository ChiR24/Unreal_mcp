#include "MCP/Tasks/McpTaskWire.h"

#include "Dom/JsonValue.h"
#include "MCP/Protocol/McpJsonRpc.h"

namespace McpTaskWire
{
namespace
{
bool IsErrorResult(const FMcpTaskStore::FTask& Task)
{
	bool bIsError = false;
	return Task.ToolResult.IsValid() && Task.ToolResult->TryGetBoolField(TEXT("isError"), bIsError) && bIsError;
}

FString MessageOf(const FMcpTaskStore::FTask& Task, const FString& LiveMessage)
{
	if (Task.IsTerminal())
	{
		return Task.StatusMessage;
	}
	if (Task.bCancelRequested)
	{
		const FString Now = LiveMessage.IsEmpty() ? FString() : FString::Printf(TEXT(" (%s)"), *LiveMessage);
		return FString::Printf(TEXT("A cancel was asked for, but the step running now cannot be interrupted%s: it runs to the end, and its result is reported."), *Now);
	}
	return LiveMessage;
}
}

FString StatusOf(const FMcpTaskStore::FTask& Task, EEra Era)
{
	switch (Task.Status)
	{
	case EMcpTaskStatus::Completed:
		return Era == EEra::Spec2025 && IsErrorResult(Task) ? TEXT("failed") : TEXT("completed");
	case EMcpTaskStatus::Failed: return TEXT("failed");
	case EMcpTaskStatus::Cancelled: return TEXT("cancelled");
	default: return TEXT("working");
	}
}

TSharedPtr<FJsonObject> TaskFields(const FString& TaskId, const FMcpTaskStore::FTask& Task, EEra Era, const FString& LiveMessage)
{
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("taskId"), TaskId);
	Out->SetStringField(TEXT("status"), StatusOf(Task, Era));
	const FString Message = MessageOf(Task, LiveMessage);
	if (!Message.IsEmpty())
	{
		Out->SetStringField(TEXT("statusMessage"), Message);
	}
	Out->SetStringField(TEXT("createdAt"), Task.CreatedAt.ToIso8601());
	Out->SetStringField(TEXT("lastUpdatedAt"), Task.UpdatedAt.ToIso8601());
	// Tasks are kept by count (FMcpTaskStore::MaxKept), on disk across restarts, never by time: no lifetime is promised.
	Out->SetField(Era == EEra::Spec2025 ? TEXT("ttl") : TEXT("ttlMs"), MakeShared<FJsonValueNull>());
	if (!Task.IsTerminal())
	{
		Out->SetNumberField(Era == EEra::Spec2025 ? TEXT("pollInterval") : TEXT("pollIntervalMs"), PollIntervalMs);
	}
	return Out;
}

TSharedPtr<FJsonObject> CreateTaskResult(const FString& TaskId, const FMcpTaskStore::FTask& Task, EEra Era, const FString& LiveMessage)
{
	TSharedPtr<FJsonObject> Fields = TaskFields(TaskId, Task, Era, LiveMessage);
	if (Era == EEra::Extension)
	{
		Fields->SetStringField(TEXT("resultType"), TEXT("task"));
		return Fields;
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetObjectField(TEXT("task"), Fields);
	return Out;
}

int32 ErrorCodeOf(const FMcpTaskStore::FTask& Task)
{
	double Code = -32603;
	if (Task.Error.IsValid())
	{
		Task.Error->TryGetNumberField(TEXT("code"), Code);
	}
	return static_cast<int32>(Code);
}

FString ErrorMessageOf(const FMcpTaskStore::FTask& Task)
{
	FString Message;
	if (Task.Error.IsValid())
	{
		Task.Error->TryGetStringField(TEXT("message"), Message);
	}
	return Message.IsEmpty() ? Task.StatusMessage : Message;
}

TSharedPtr<FJsonObject> ExtensionDetailed(const FString& TaskId, const FMcpTaskStore::FTask& Task, const FString& LiveMessage)
{
	TSharedPtr<FJsonObject> Out = TaskFields(TaskId, Task, EEra::Extension, LiveMessage);
	Out->SetStringField(TEXT("resultType"), TEXT("complete"));
	if (Task.Status == EMcpTaskStatus::Completed && Task.ToolResult.IsValid())
	{
		Out->SetObjectField(TEXT("result"), Task.ToolResult);
	}
	else if (Task.Status == EMcpTaskStatus::Failed)
	{
		TSharedPtr<FJsonObject> Error = MakeShared<FJsonObject>();
		Error->SetNumberField(TEXT("code"), ErrorCodeOf(Task));
		Error->SetStringField(TEXT("message"), ErrorMessageOf(Task));
		Out->SetObjectField(TEXT("error"), Error);
	}
	return Out;
}

// tasks/result: what the call itself answered, marked as this task's (2025-11-25 requires related-task on it). A task
// that failed without a result answers its JSON-RPC error; a cancelled one that never ran answers a CANCELLED result.
FString ResultBody(const TSharedPtr<FJsonValue>& Id, const FString& TaskId, const FMcpTaskStore::FTask& Task)
{
	if (!Task.ToolResult.IsValid() && Task.Status == EMcpTaskStatus::Failed)
	{
		return FMcpJsonRpc::BuildError(Id, McpTaskWire::ErrorCodeOf(Task), McpTaskWire::ErrorMessageOf(Task));
	}
	TSharedPtr<FJsonObject> Result = Task.ToolResult.IsValid()
		? MakeShared<FJsonObject>(*Task.ToolResult)
		: FMcpJsonRpc::BuildToolResult(false, Task.StatusMessage, nullptr, TEXT("CANCELLED"));
	const TSharedPtr<FJsonObject>* OldMeta = nullptr;
	TSharedPtr<FJsonObject> Meta = Result->TryGetObjectField(TEXT("_meta"), OldMeta) && OldMeta
		? MakeShared<FJsonObject>(**OldMeta) : MakeShared<FJsonObject>();
	TSharedPtr<FJsonObject> Related = MakeShared<FJsonObject>();
	Related->SetStringField(TEXT("taskId"), TaskId);
	Meta->SetObjectField(TEXT("io.modelcontextprotocol/related-task"), Related);
	Result->SetObjectField(TEXT("_meta"), Meta);
	return FMcpJsonRpc::BuildResponse(Id, Result);
}
}
