#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "MCP/Tasks/McpTaskStore.h"

// The wire shapes of a task in the two eras that define one. Spec2025: MCP 2025-11-25's tasks utility, for a session
// client (capabilities.tasks, a tool's execution.taskSupport, params.task, tasks/get, tasks/result, tasks/list and
// tasks/cancel; ttl and pollInterval). Extension: the 2026-07-28 io.modelcontextprotocol/tasks extension (server-
// directed, resultType "task", tasks/get carries the result, ttlMs and pollIntervalMs).
namespace McpTaskWire
{
enum class EEra : uint8
{
	Spec2025,
	Extension
};

constexpr int32 PollIntervalMs = 2000;

// The task's status word. 2025-11-25 calls a tool result with isError a failed task; the extension calls it completed.
FString StatusOf(const FMcpTaskStore::FTask& Task, EEra Era);

// taskId, status, statusMessage, createdAt, lastUpdatedAt, ttl and pollInterval (both by the era's names). LiveMessage
// says what a working task is doing now.
TSharedPtr<FJsonObject> TaskFields(const FString& TaskId, const FMcpTaskStore::FTask& Task, EEra Era, const FString& LiveMessage);

// What a call answers when it becomes a task: { task: {...} } in 2025-11-25, resultType "task" and the fields in the
// extension.
TSharedPtr<FJsonObject> CreateTaskResult(const FString& TaskId, const FMcpTaskStore::FTask& Task, EEra Era, const FString& LiveMessage);

// The extension's tasks/get answer: the fields, plus result once completed and error once failed.
TSharedPtr<FJsonObject> ExtensionDetailed(const FString& TaskId, const FMcpTaskStore::FTask& Task, const FString& LiveMessage);

// The JSON-RPC error a failed task without a result reports, as code and message.
int32 ErrorCodeOf(const FMcpTaskStore::FTask& Task);
FString ErrorMessageOf(const FMcpTaskStore::FTask& Task);

// tasks/result: the call's own result marked with related-task (2025-11-25 requires it), as a JSON-RPC response. A task
// that failed without a result answers its error; a cancelled one that never ran answers a CANCELLED result.
FString ResultBody(const TSharedPtr<FJsonValue>& Id, const FString& TaskId, const FMcpTaskStore::FTask& Task);

// Of Copied (the tasks/result waiters a settle read for TaskId), those still held in Waiters, taken out of it: the ones
// this settle answers. One that joined after the copy stays for the settle its own join runs, and one another settle took
// already is not answered twice. Called under the lock that guards Waiters.
template <typename WaiterType>
TArray<WaiterType> TakeWaiters(TMultiMap<FString, WaiterType>& Waiters, const FString& TaskId, TArray<WaiterType> Copied)
{
	Copied.RemoveAll([&Waiters, &TaskId](const WaiterType& Each) { return Waiters.RemoveSingle(TaskId, Each) == 0; });
	return Copied;
}
}
