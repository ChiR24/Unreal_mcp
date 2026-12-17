// McpPathGateRenderQueueTests.cpp — the Movie Render Queue is one for the whole editor. A caller held to content paths
// reaches only the jobs that render its own content (sequence and map inside its paths): another team's job is never
// found, counted, picked as the queue's last, put down by its onlyJob or rendered by its start, nor weighed by its queue
// limits, and a job naming its own sequence on another team's map is not its own.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MOVIE_RENDER_PIPELINE
#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"
#include "EngineWireSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "MoviePipelineQueue.h"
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
#endif
