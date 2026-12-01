#include "MCP/Tasks/McpTaskStore.h"
#include "MCP/Tasks/McpTaskWire.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

namespace
{
TSharedPtr<FJsonObject> ToolResult(bool bIsError)
{
	TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	Result->SetBoolField(TEXT("isError"), bIsError);
	return Result;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTaskStoreLifecycleTest,
	"EngineWire.Protocol.Tasks.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTaskStoreLifecycleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpTaskStore Store;
	const FDateTime Started = FDateTime::UtcNow();
	Store.NoteRunning(TEXT("t1"), TEXT("Writer"), TEXT("system_control.package_project"), Started);
	FMcpTaskStore::FTask Task;
	TestFalse(TEXT("principal match is case-sensitive"), Store.Find(TEXT("t1"), TEXT("writer"), Task));
	TestTrue(TEXT("the sender reads its task"), Store.Find(TEXT("t1"), TEXT("Writer"), Task));
	TestTrue(TEXT("created at the call's start, working"), Task.CreatedAt == Started && Task.Status == EMcpTaskStatus::Working);
	Store.NoteDone(TEXT("t1"), MakeShared<FJsonObject>(), ToolResult(false));
	TestFalse(TEXT("an ended task cannot be cancelled"), Store.NoteCancelled(TEXT("t1"), TEXT("no")));
	Store.Find(TEXT("t1"), TEXT("Writer"), Task);
	TestTrue(TEXT("a finished task stays finished"), Task.Status == EMcpTaskStatus::Completed && Task.ToolResult.IsValid());

	Store.NoteRunning(TEXT("t2"), TEXT("Writer"), TEXT("x"), Started);
	TestTrue(TEXT("a working task can be cancelled"), Store.NoteCancelled(TEXT("t2"), TEXT("Cancelled: x was stopped.")));
	Store.NoteDone(TEXT("t2"), MakeShared<FJsonObject>(), ToolResult(true));
	Store.Find(TEXT("t2"), TEXT("Writer"), Task);
	TestTrue(TEXT("a cancelled task stays cancelled and keeps what its stopped work answered"),
		Task.Status == EMcpTaskStatus::Cancelled && Task.ToolResult.IsValid());

	Store.NoteRunning(TEXT("t3"), TEXT("Writer"), TEXT("x"), Started);
	Store.NoteCancelRequested(TEXT("t3"));
	Store.Find(TEXT("t3"), TEXT("Writer"), Task);
	TestTrue(TEXT("a step that cannot stop stays working with the request noted"), !Task.IsTerminal() && Task.bCancelRequested);
	Store.NoteRunning(TEXT("other"), TEXT("Reader"), TEXT("x"), Started);
	TestEqual(TEXT("a list holds only the caller's tasks"), Store.List(TEXT("Writer")).Num(), 3);
	TestEqual(TEXT("newest first"), Store.List(TEXT("Writer"))[0].Key, FString(TEXT("t3")));
	for (int32 Index = 0; Index < FMcpTaskStore::MaxKept; ++Index)
	{
		Store.NoteRunning(FString::Printf(TEXT("n%d"), Index), TEXT("Writer"), TEXT("x"), Started);
	}
	TestFalse(TEXT("an ended task is dropped once the caller keeps MaxKept"), Store.Find(TEXT("t1"), TEXT("Writer"), Task));
	TestTrue(TEXT("a task still working is never dropped"), Store.Find(TEXT("t3"), TEXT("Writer"), Task));
	TestTrue(TEXT("another caller's task is not dropped for this caller's"), Store.Find(TEXT("other"), TEXT("Reader"), Task));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTaskStorePerPrincipalTest,
	"EngineWire.Protocol.Tasks.PerPrincipalCap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTaskStorePerPrincipalTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpTaskStore Store;
	const FDateTime Started = FDateTime::UtcNow();
	Store.NoteRunning(TEXT("reader-running"), TEXT("Reader"), TEXT("system_control.package_project"), Started);
	Store.NoteRunning(TEXT("reader-done"), TEXT("Reader"), TEXT("x"), Started);
	Store.NoteDone(TEXT("reader-done"), MakeShared<FJsonObject>(), ToolResult(false));
	// Another caller fills its own budget twice over, its tasks ending as they go.
	for (int32 Index = 0; Index < 2 * FMcpTaskStore::MaxKept; ++Index)
	{
		const FString Id = FString::Printf(TEXT("w%d"), Index);
		Store.NoteRunning(Id, TEXT("Writer"), TEXT("x"), Started);
		Store.NoteDone(Id, MakeShared<FJsonObject>(), ToolResult(false));
	}
	FMcpTaskStore::FTask Task;
	TestTrue(TEXT("one caller's tasks never drop another's running task"), Store.Find(TEXT("reader-running"), TEXT("Reader"), Task)
		&& Task.Status == EMcpTaskStatus::Working);
	TestTrue(TEXT("nor its ended one"), Store.Find(TEXT("reader-done"), TEXT("Reader"), Task));
	TestEqual(TEXT("each caller keeps up to MaxKept"), Store.List(TEXT("Writer")).Num(), FMcpTaskStore::MaxKept);
	TestFalse(TEXT("its oldest ended task went first"), Store.Find(TEXT("w0"), TEXT("Writer"), Task));
	Store.NoteDone(TEXT("reader-running"), MakeShared<FJsonObject>(), ToolResult(false));
	TestTrue(TEXT("so the running task's end is still recorded"), Store.Find(TEXT("reader-running"), TEXT("Reader"), Task)
		&& Task.Status == EMcpTaskStatus::Completed);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTaskStoreRestartTest,
	"EngineWire.Protocol.Tasks.Restart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTaskStoreRestartTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Dir = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("McpTaskStoreTest"), FGuid::NewGuid().ToString());
	const FString Running = FGuid::NewGuid().ToString();
	const FString Finished = FGuid::NewGuid().ToString();
	{
		FMcpTaskStore Before;
		Before.SetDirectory(Dir);
		Before.NoteRunning(Running, TEXT("Writer"), TEXT("system_control.package_project"), FDateTime::UtcNow());
		Before.NoteRunning(Finished, TEXT("Writer"), TEXT("build_environment.build_lighting"), FDateTime::UtcNow());
		Before.NoteDone(Finished, MakeShared<FJsonObject>(), ToolResult(false));
	}
	FMcpTaskStore After; // the editor started again
	After.SetDirectory(Dir);
	FMcpTaskStore::FTask Task;
	TestTrue(TEXT("a task still running when the editor closed is kept"), After.Find(Running, TEXT("Writer"), Task));
	TestTrue(TEXT("and reported failed as lost, with why"), Task.Status == EMcpTaskStatus::Failed &&
		Task.StatusMessage == FMcpTaskStore::LostMessage() && McpTaskWire::ErrorCodeOf(Task) == -32603);
	TestEqual(TEXT("its label survives"), Task.Label, FString(TEXT("system_control.package_project")));
	TestTrue(TEXT("a finished task keeps its result across the restart"), After.Find(Finished, TEXT("Writer"), Task) &&
		Task.Status == EMcpTaskStatus::Completed && Task.ToolResult.IsValid());
	TestFalse(TEXT("still bound to its principal"), After.Find(Finished, TEXT("Reader"), Task));
	IFileManager::Get().DeleteDirectory(*Dir, false, true);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTaskWireTest,
	"EngineWire.Protocol.Tasks.Wire",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTaskWireTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpTaskWire;
	FMcpTaskStore::FTask Task;
	Task.CreatedAt = Task.UpdatedAt = FDateTime::UtcNow();
	const TSharedPtr<FJsonObject> Extension = CreateTaskResult(TEXT("t1"), Task, EEra::Extension, TEXT("busy"));
	TestEqual(TEXT("an extension handle says resultType task"), Extension->GetStringField(TEXT("resultType")), FString(TEXT("task")));
	TestTrue(TEXT("with ttlMs and pollIntervalMs"), Extension->HasField(TEXT("ttlMs")) && Extension->HasField(TEXT("pollIntervalMs")));
	const TSharedPtr<FJsonObject> Spec = CreateTaskResult(TEXT("t1"), Task, EEra::Spec2025, TEXT("busy"));
	const TSharedPtr<FJsonObject>* Wrapped = nullptr;
	TestTrue(TEXT("a 2025-11-25 handle is wrapped in task, with ttl and pollInterval"), Spec->TryGetObjectField(TEXT("task"), Wrapped) &&
		(*Wrapped)->HasField(TEXT("ttl")) && (*Wrapped)->HasField(TEXT("pollInterval")) && !Spec->HasField(TEXT("resultType")));
	TestEqual(TEXT("working says what it is doing"), (*Wrapped)->GetStringField(TEXT("statusMessage")), FString(TEXT("busy")));

	Task.Status = EMcpTaskStatus::Completed;
	Task.ToolResult = ToolResult(true);
	TestEqual(TEXT("2025-11-25 calls an isError result failed"), StatusOf(Task, EEra::Spec2025), FString(TEXT("failed")));
	TestEqual(TEXT("the extension calls it completed"), StatusOf(Task, EEra::Extension), FString(TEXT("completed")));
	const TSharedPtr<FJsonObject> Done = ExtensionDetailed(TEXT("t1"), Task, FString());
	TestTrue(TEXT("tasks/get carries the result once completed, no poll interval"),
		Done->HasField(TEXT("result")) && !Done->HasField(TEXT("pollIntervalMs")) && Done->GetStringField(TEXT("resultType")) == TEXT("complete"));

	FMcpTaskStore::FTask Lost;
	Lost.Status = EMcpTaskStatus::Failed;
	Lost.StatusMessage = FMcpTaskStore::LostMessage();
	const TSharedPtr<FJsonObject> Failed = ExtensionDetailed(TEXT("t2"), Lost, FString());
	const TSharedPtr<FJsonObject>* Error = nullptr;
	TestTrue(TEXT("a lost task answers its error"), Failed->TryGetObjectField(TEXT("error"), Error) &&
		(*Error)->GetStringField(TEXT("message")) == FMcpTaskStore::LostMessage());

	FMcpTaskStore::FTask Asked;
	Asked.bCancelRequested = true;
	TestTrue(TEXT("a cancel that cannot stop the step is said plainly"),
		TaskFields(TEXT("t3"), Asked, EEra::Extension, TEXT("cooking"))->GetStringField(TEXT("statusMessage")).Contains(TEXT("cannot be interrupted")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
