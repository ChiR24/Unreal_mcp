// McpPathGateRenderQueueTests.cpp — the Movie Render Queue is one for the whole editor. A caller held to content paths
// reaches only the jobs that render its own content (sequence and map inside its paths): another team's job is never
// found, counted, picked as the queue's last, put down by its onlyJob or rendered by its start, nor weighed by its queue
// limits, and a job naming its own sequence on another team's map is not its own. The queue does not change while a
// render runs, and the jobs a held caller's render put down stay down until that render is over. A job refused for its map
// leaves the queue and every asset as they were.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MOVIE_RENDER_PIPELINE
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"
#include "Editor.h"
#include "EngineWireSettings.h"
#include "EngineWireSubsystem.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MoviePipelinePythonHostExecutor.h"
#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "PlayInEditorDataTypes.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

namespace McpPathGateRenderQueueTest
{
// A job of Sequence on Map with that id, in Queue (a queue of the test's own: the editor's is left alone).
UMoviePipelineExecutorJob* Job(UMoviePipelineQueue& Queue, const FString& Sequence, const FString& Map, const FString& Id)
{
	UMoviePipelineExecutorJob* Made = Queue.AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
	Made->Sequence = FSoftObjectPath(Sequence + TEXT(".") + FPackageName::GetShortName(Sequence));
	Made->Map = FSoftObjectPath(Map + TEXT(".") + FPackageName::GetShortName(Map));
	Made->JobName = Id;
	Made->UserData = FString(McpSequenceMovieRender::RenderJobIdPrefix) + Id;
	Made->SetIsEnabled(true);
	return Made;
}

// What ResolveJob answers Payload, as one line: the job's name, else the refusal with Asked put as <asked>.
FString Resolved(UMoviePipelineQueue& Queue, const TSharedPtr<FJsonObject>& Payload, const FString& Asked)
{
	FString Message, Code;
	const UMoviePipelineExecutorJob* Found = McpSequenceMovieRender::ResolveJob(Payload, &Queue, Message, Code);
	return Found ? Found->JobName : (Code + TEXT(": ") + Message.Replace(*Asked, TEXT("<asked>")));
}

// Handler's reply to Caller's Fields: "ok", else the refusal's code.
FString Answer(decltype(&McpSequenceMovieRender::HandleQueueRender) Handler, const FMcpCapabilityPrincipal& Caller,
	const TMap<FString, FString>& Fields)
{
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UEngineWireSubsystem* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
	const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]() { Handler(Bridge, Id, McpTestFields(Fields), nullptr); }, false);
	return Reply.bCaptured && Reply.bSuccess ? FString(TEXT("ok")) : Reply.ErrorCode;
}
} // namespace McpPathGateRenderQueueTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRenderQueueTest, "EngineWire.PathGate.RenderQueue",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateRenderQueueTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateRenderQueueTest;
	const FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Owner = Fixture.A;
	Owner.Identity = TEXT("scoped:owner");
	Owner.AllowedPathPrefixes.Reset();
	UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>();
	UMoviePipelineExecutorJob* A1 = Job(*Queue, Fixture.TeamA + TEXT("/SEQ_A"), Fixture.TeamA + TEXT("/L_A"), TEXT("JobA1"));
	// Team A's sequence on Team B's map: the render's Play copies Team B's level, so the job is not Team A's.
	UMoviePipelineExecutorJob* Mixed = Job(*Queue, Fixture.TeamA + TEXT("/SEQ_A"), Fixture.TeamB + TEXT("/L_B"), TEXT("JobMixed"));
	UMoviePipelineExecutorJob* B1 = Job(*Queue, Fixture.TeamB + TEXT("/SEQ_B"), Fixture.TeamB + TEXT("/L_B"), TEXT("JobB1"));

	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const TArray<UMoviePipelineExecutorJob*> Reached = McpSequenceMovieRender::JobsInReach(Queue);
		TestTrue(TEXT("Team A reaches its own job alone"), Reached.Num() == 1 && Reached[0] == A1);
		TestFalse(TEXT("a job of Team A's sequence on Team B's map is not Team A's"), McpSequenceMovieRender::JobInReach(Mixed));

		// Team B's job by id or name is answered as a job no one has.
		const FString Fake = TEXT("0123456789ABCDEF");
		TestEqual(TEXT("Team B's job id is answered as a made-up one"),
			Resolved(*Queue, McpTestFields({ { TEXT("jobId"), TEXT("JobB1") } }), TEXT("JobB1")),
			Resolved(*Queue, McpTestFields({ { TEXT("jobId"), Fake } }), Fake));
		TestEqual(TEXT("Team B's job name is answered as a made-up one"),
			Resolved(*Queue, McpTestFields({ { TEXT("renderJobName"), TEXT("JobB1") } }), TEXT("JobB1")),
			Resolved(*Queue, McpTestFields({ { TEXT("renderJobName"), TEXT("JobNobody") } }), TEXT("JobNobody")));
		TestEqual(TEXT("no job named: Team A's last job, never Team B's (the queue's last)"),
			Resolved(*Queue, McpTestFields({}), FString()), FString(TEXT("JobA1")));
		TestEqual(TEXT("its own job by id"), Resolved(*Queue, McpTestFields({ { TEXT("jobId"), TEXT("JobA1") } }), FString()),
			FString(TEXT("JobA1")));

		double Count = -1;
		McpSequenceMovieRender::BuildJobResult(A1, Queue)->TryGetNumberField(TEXT("queueJobCount"), Count);
		TestEqual(TEXT("Team A's queueJobCount counts its own jobs"), Count, 1.0);

		// Its render runs its own jobs alone: every other enabled job is put down, and the teardown puts it back.
		TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> Previous;
		McpSequenceMovieRender::HoldRenderToReach(Queue, Previous);
		TestTrue(TEXT("Team A's render leaves its own job enabled"), A1->IsEnabled());
		TestFalse(TEXT("Team A's render puts Team B's job down"), B1->IsEnabled());
		TestFalse(TEXT("Team A's render puts the job on Team B's map down"), Mixed->IsEnabled());
		McpSequenceMovieRender::RestoreJobEnabledStates(Previous);
		TestTrue(TEXT("the teardown enables Team B's job again"), B1->IsEnabled() && Mixed->IsEnabled());
	}

	// Queue limits weigh the jobs the caller reaches: with room for one job, the queue's three refuse only a caller who
	// reaches them all, never Team A, whose own job is one.
	UEngineWireSettings* Settings = GetMutableDefault<UEngineWireSettings>();
	const int32 EnabledBefore = Settings->MaxMovieRenderEnabledJobs;
	const int32 QueuedBefore = Settings->MaxMovieRenderQueueJobs;
	ON_SCOPE_EXIT
	{
		Settings->MaxMovieRenderEnabledJobs = EnabledBefore;
		Settings->MaxMovieRenderQueueJobs = QueuedBefore;
	};
	Settings->MaxMovieRenderEnabledJobs = 1;
	Settings->MaxMovieRenderQueueJobs = 1;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		FString Message, Code;
		TestTrue(TEXT("other teams' jobs do not fill Team A's queue"),
			McpSequenceMovieRender::ValidateQueueResourceLimits(Queue, Message, Code));
	}
	{
		// Positive controls: a caller not held to paths reaches, counts and is limited by every job.
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Owner);
		FString Message, Code;
		TestFalse(TEXT("positive control: the queue's limits refuse a caller not held to paths"),
			McpSequenceMovieRender::ValidateQueueResourceLimits(Queue, Message, Code));
		TestEqual(TEXT("positive control: it reaches every job"), McpSequenceMovieRender::JobsInReach(Queue).Num(), 3);
		TestEqual(TEXT("positive control: no job named is the queue's last"), Resolved(*Queue, McpTestFields({}), FString()),
			FString(TEXT("JobB1")));
		TArray<TPair<TWeakObjectPtr<UMoviePipelineExecutorJob>, bool>> Previous;
		McpSequenceMovieRender::HoldRenderToReach(Queue, Previous);
		TestTrue(TEXT("positive control: its render puts no job down"), Previous.Num() == 0 && B1->IsEnabled());
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.B);
		TestEqual(TEXT("positive control: Team B reaches its own job"),
			Resolved(*Queue, McpTestFields({ { TEXT("jobId"), TEXT("JobB1") } }), FString()), FString(TEXT("JobB1")));
	}
	Queue->DeleteAllJobs();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRenderHoldTest, "EngineWire.PathGate.RenderHold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The editor's own queue while an executor holds it as a render does (this one renders nothing): Team A's render has put
// Team B's job down, and the render goes from job to job of the live queue.
bool FMcpPathGateRenderHoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateRenderQueueTest;
	FString Message, Code;
	UMoviePipelineQueueSubsystem* Queues = McpSequenceMovieRender::GetQueueSubsystem(Message, Code);
	if (!Queues || Queues->GetActiveExecutor() || GEditor->IsPlaySessionInProgress())
	{
		AddError(TEXT("The Movie Render Queue is not free: ") + Message);
		return false;
	}
	const FMcpPathGateFixture Fixture;
	const FString Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UMoviePipelineQueue* Queue = Queues->GetQueue();
	const bool bWasDirty = MCP_GET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue);
	UMoviePipelineExecutorJob* A1 = Job(*Queue, Fixture.TeamA + TEXT("/SEQ_A"), Fixture.TeamA + TEXT("/L_A"), TEXT("A") + Id);
	UMoviePipelineExecutorJob* B1 = Job(*Queue, Fixture.TeamB + TEXT("/SEQ_B"), Fixture.TeamB + TEXT("/L_B"), TEXT("B") + Id);
	ON_SCOPE_EXIT
	{
		for (UMoviePipelineExecutorJob* Made : {A1, B1})
		{
			if (Queue->GetJobs().Contains(Made))
			{
				Queue->DeleteJob(Made);
			}
		}
		MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, bWasDirty);
	};
	const TMap<FString, FString> JobB = {{TEXT("jobId"), B1->JobName}};
	const int32 Queued = Queue->GetJobs().Num();

	UMoviePipelineExecutorBase* Executor = NewObject<UMoviePipelinePythonHostExecutor>(Queues);
	const TSharedRef<McpSequenceMovieRender::FRenderWaitState> State = MakeShared<McpSequenceMovieRender::FRenderWaitState>();
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		McpSequenceMovieRender::HoldRenderToReach(Queue, State->OnlyJobPreviousEnabled);
	}
	Queues->RenderQueueWithExecutorInstance(Executor);

	// A job queued, made or removed now would join Team A's render or be undone by its end: each is refused, for its owner too.
	const FString Rendering = TEXT("MRQ_ALREADY_RENDERING");
	TestEqual(TEXT("queue_render while a render runs"), Answer(&McpSequenceMovieRender::HandleQueueRender, Fixture.B, JobB), Rendering);
	TestEqual(TEXT("create_render_job while a render runs"),
		Answer(&McpSequenceMovieRender::HandleCreateRenderJob, Fixture.B, {{TEXT("sequencePath"), Fixture.TeamB + TEXT("/SEQ_B")}}), Rendering);
	TestEqual(TEXT("remove_render_job while a render runs"), Answer(&McpSequenceMovieRender::HandleRemoveRenderJob, Fixture.B, JobB), Rendering);
	TestTrue(TEXT("Team B's job is still queued and still down"), Queue->GetJobs().Num() == Queued && !B1->IsEnabled());

	// The call ends before the render does (its client left while Play was still to start): the render goes on without
	// Team B's job, which is enabled again only once the render is over.
	GEditor->RequestPlaySession(FRequestPlaySessionParams());
	McpSequenceMovieRender::DiscardPreparedRenderStart(Executor, State);
	GEditor->CancelRequestPlaySession();
	TestFalse(TEXT("Team B's job stays down while the render goes on"), B1->IsEnabled());
	Executor->OnExecutorFinished().Broadcast(Executor, true);
	TestTrue(TEXT("Team B's job is enabled again once the render is over"), B1->IsEnabled());

	// Positive control: with no render running, Team B changes its part of the queue again.
	TestEqual(TEXT("remove_render_job once the render is over"),
		Answer(&McpSequenceMovieRender::HandleRemoveRenderJob, Fixture.B, JobB), FString(TEXT("ok")));
	TestFalse(TEXT("Team B's job is out of the queue"), Queue->GetJobs().Contains(B1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateRenderRefusedTest, "EngineWire.PathGate.RenderRefused",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// create_render_job without mapPath gives the job the level open in the editor, outside Team A's paths: the refusal takes
// out the job it made and nothing else, though Team A may delete the asset whose name a job without an id would give its
// render graph (/Game/EngineWire/RenderGraphs/MRG_<job id>).
bool FMcpPathGateRenderRefusedTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateRenderQueueTest;
	FString Message, Code;
	UMoviePipelineQueueSubsystem* Queues = McpSequenceMovieRender::GetQueueSubsystem(Message, Code);
	const FString Folder = TEXT("/Game/EngineWire/RenderGraphs");
	const FString NoId = Folder + TEXT("/MRG_");
	if (!Queues || Queues->GetActiveExecutor() || FPackageName::DoesPackageExist(NoId))
	{
		AddError(FString::Printf(TEXT("The Movie Render Queue is not free, or %s exists already: %s"), *NoId, *Message));
		return false;
	}
	FMcpPathGateFixture Fixture;
	Fixture.Make<ULevelSequence>(Fixture.TeamA, TEXT("SEQ_A"))->Initialize();
	ULevelSequence* Kept = NewObject<ULevelSequence>(McpCreatePackageOrNull(NoId), TEXT("MRG_"), RF_Public | RF_Standalone);
	Kept->Initialize();
	FAssetRegistryModule::AssetCreated(Kept);
	ON_SCOPE_EXIT
	{
		McpSafeOperations::McpDeleteAssetAndFile(NoId + TEXT(".MRG_"));
	};
	if (!TestTrue(TEXT("the asset is saved"), McpSafeOperations::McpSafeAssetSave(Kept) && FPackageName::DoesPackageExist(NoId)))
	{
		return false;
	}
	FMcpCapabilityPrincipal Caller = Fixture.A;
	Caller.AllowedPathPrefixes.Add(Folder);
	const int32 Queued = Queues->GetQueue()->GetJobs().Num();
	TestEqual(TEXT("a job on the open level is refused"),
		Answer(&McpSequenceMovieRender::HandleCreateRenderJob, Caller, {{TEXT("sequencePath"), Fixture.TeamA + TEXT("/SEQ_A")}}),
		FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("no job is left in the queue"), Queues->GetQueue()->GetJobs().Num(), Queued);
	TestTrue(TEXT("the asset it did not make is still there"), FPackageName::DoesPackageExist(NoId));
	return true;
}
#endif
