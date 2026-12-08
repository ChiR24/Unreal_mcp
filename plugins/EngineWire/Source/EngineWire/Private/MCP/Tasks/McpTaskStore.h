#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"

enum class EMcpTaskStatus : uint8
{
	Working,
	Completed,
	Failed,
	Cancelled
};

// What a cancel did: no such task for the caller, it had already ended, its work was stopped (or dropped from the
// queue), or the step running cannot be interrupted.
enum class EMcpTaskCancel : uint8
{
	NotFound,
	Ended,
	Stopped,
	Requested
};

/**
 * Calls that became tasks: answered "still running" at the client's time limit (FMcpNativeTransport::AnswerStillRunning)
 * or task-augmented by the client (params.task), and their outcome once done. Read back by manage_tools
 * get_task_result / cancel_task and by the tasks methods of both protocol eras (tasks/get, tasks/result, tasks/list,
 * tasks/cancel). Keyed by the task id the answer gave, readable only by the principal that sent the call. Each principal
 * keeps up to MaxKept tasks, more only while more than that are still working: a new task drops that principal's
 * oldest ended task, never another principal's and never one still working. Each task is also kept on disk
 * (SetDirectory), written before its handle is answered: a task the editor was still running when it closed or crashed
 * is reported failed after the restart, with why, instead of vanishing, and a finished one still answers its result.
 * Thread-safe.
 */
class FMcpTaskStore
{
public:
	static constexpr int32 MaxKept = 32;
	// A result above this many characters is answered while the editor runs but not kept across a restart.
	static constexpr int32 MaxPersistedChars = 1 << 20;

	struct FTask
	{
		FString Principal;
		FString Label;                       // what the call was ("system_control.package_project")
		EMcpTaskStatus Status = EMcpTaskStatus::Working;
		FString StatusMessage;
		TSharedPtr<FJsonObject> Outcome;     // get_task_result's outcome, once the work ended
		TSharedPtr<FJsonObject> ToolResult;  // the call's own CallToolResult, once the work ended
		TSharedPtr<FJsonObject> Error;       // the JSON-RPC error of a task that failed without a result
		FDateTime CreatedAt;
		FDateTime UpdatedAt;
		// A cancel was asked for while the step ran, and that step cannot be interrupted: it runs to the end.
		bool bCancelRequested = false;

		bool IsTerminal() const { return Status != EMcpTaskStatus::Working; }
	};

	/** Where tasks are kept on disk; loads what an earlier editor run left there. Empty keeps them in memory only. */
	void SetDirectory(const FString& Directory);

	/** The call, started at CreatedAt, became a task for this principal. */
	void NoteRunning(const FString& TaskId, const FString& Principal, const FString& Label, const FDateTime& CreatedAt);

	/**
	 * The work ended with this reply. A cancelled task stays cancelled and keeps the reply as what the work did. A task not
	 * noted running yet (the work ended while its task answer was on the way) is kept for Principal, ended, and
	 * NoteRunning then only dates and names it.
	 */
	void NoteDone(const FString& TaskId, const FString& Principal, const TSharedPtr<FJsonObject>& Outcome, const TSharedPtr<FJsonObject>& ToolResult);

	/** The work was stopped. False (and nothing changes) when the task is unknown or already ended. */
	bool NoteCancelled(const FString& TaskId, const FString& Message);

	/** A cancel was asked for a step that cannot be interrupted; the task goes on. */
	void NoteCancelRequested(const FString& TaskId);

	/** False when the task is not kept or belongs to another principal. */
	bool Find(const FString& TaskId, const FString& Principal, FTask& OutTask) const;

	/** This principal's tasks, newest first. */
	TArray<TPair<FString, FTask>> List(const FString& Principal) const;

	/** What a task the editor was still running when it last closed reports after the restart. */
	static FString LostMessage();

private:
	FTask& FindOrAddLocked(const FString& TaskId, const FString& Principal);
	void MakeRoomLocked(const FString& Principal);
	void SaveLocked(const FString& TaskId, const FTask& Task) const;
	FString FileFor(const FString& TaskId) const;

	mutable FCriticalSection Mutex;
	TMap<FString, FTask> Entries;
	TArray<FString> Order;
	FString Directory;
};
