// McpPathGateSharedTests.cpp — what callers of one editor share, as a caller held to content paths meets it. It leases
// only by path, and is told nothing of other callers' leases outside its paths: not whose a lease is, its note, its other
// targets, nor that one outside them was taken. Its run of a recipe leaves the recipe file, every caller's, as it was.
// It stops only a Movie Render Queue render its own start_render began.

#include "Core/Swarm/McpLeases.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Swarm/McpSwarm.h"
#include "Domains/Scripts/McpRecipeParts.h"
#include "Domains/Scripts/McpRecipes.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"
#if MCP_HAS_MOVIE_RENDER_PIPELINE
#include "Domains/Sequence/MovieRender/McpSeqMRQCompletion.h"
#include "MoviePipelinePIEExecutor.h"
#endif

namespace McpPathGateSharedTest
{
// system_control lease as Caller sends it, with one target when Target is not empty.
FMcpCapturedResponse LeaseCall(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const TCHAR* Op,
                               const FString& Target, const FString& Id)
{
	const TSharedPtr<FJsonObject> Payload = McpTestFields({ { TEXT("subAction"), TEXT("lease") }, { TEXT("op"), Op } });
	if (!Target.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Targets;
		Targets.Add(MakeShared<FJsonValueString>(Target));
		Payload->SetArrayField(TEXT("targets"), Targets);
	}
	McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
	const FMcpCapturedResponse Reply =
		McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); }, false);
	McpPrequeueGate::ForgetRequestPrincipal(Id);
	return Reply;
}

// What lease list shows Caller: its message and the number of rows.
FString LeasesShown(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const FString& Id)
{
	const FMcpCapturedResponse Reply = LeaseCall(Subsystem, Caller, TEXT("list"), FString(), Id);
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	const int32 Count = Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("leases"), Rows) && Rows ? Rows->Num() : -1;
	return FString::Printf(TEXT("%s (%d rows)"), *Reply.Message, Count);
}

// A caller not held to paths, beside the fixture's two teams.
FMcpCapabilityPrincipal Unheld(const FMcpPathGateFixture& Fixture)
{
	FMcpCapabilityPrincipal Owner = Fixture.A;
	Owner.Identity = TEXT("scoped:owner");
	Owner.AllowedPathPrefixes.Reset();
	return Owner;
}

// system_control rollback_agent as Caller sends it, naming Agent when it is not empty. The gate keeps the caller under
// the call's id and the dispatch makes it the running request's principal (ProcessAutomationRequest, RunLatentReply), so
// the handler reads whose work it is from the one and whether that caller is held to paths from the other, as on /mcp
// and the bridge.
FMcpCapturedResponse RollbackCall(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Caller, const FString& Agent,
                                  const FString& Id)
{
	const TSharedPtr<FJsonObject> Payload = McpTestFields({ { TEXT("subAction"), TEXT("rollback_agent") } });
	if (!Agent.IsEmpty())
	{
		Payload->SetStringField(TEXT("agent"), Agent);
	}
	McpPrequeueGate::RememberRequestPrincipal(Id, Caller);
	FMcpCapturedResponse Reply;
	{
		const McpCapabilityPrincipal::FActiveRequestScope CallerScope(&Caller);
		Reply = McpCaptureResponse(Id, [&] { Subsystem.RunHandlerInProcess(Id, TEXT("system_control"), Payload, nullptr); }, false);
	}
	McpPrequeueGate::ForgetRequestPrincipal(Id);
	return Reply;
}
} // namespace McpPathGateSharedTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSharedLeasesTest, "EngineWire.PathGate.Shared.Leases",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSharedLeasesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSharedTest;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the subsystem is up"), Subsystem))
	{
		return false;
	}
	const FMcpPathGateFixture Fixture;
	const FMcpCapabilityPrincipal Owner = Unheld(Fixture);
	const FString Refused = TEXT("PATH_NOT_PERMITTED");

	// Another caller's lease outside Team A's paths leaves what Team A is shown unchanged; one over its folder is shown
	// without holder, note or the targets outside its paths.
	McpLeases::FLease OnB, OnRoot;
	TArray<McpLeases::FLease> Conflicts;
	const FString Note = TEXT("moving TeamB props");
	const FString ShownBefore = LeasesShown(*Subsystem, Fixture.A, TEXT("shared-leases-before"));
	TestTrue(TEXT("the owner leases Team B's folder and a label"),
		McpLeases::Acquire(Owner.Identity, { Fixture.TeamB, TEXT("actor:Rock") }, 60.0, Note, OnB, Conflicts));
	TestFalse(TEXT("Team A is shown nothing of a lease outside its paths"), McpLeases::ToJsonFor(OnB, Fixture.A).IsValid());
	TestTrue(TEXT("positive control: the owner is shown its own lease whole"), McpLeases::ToJsonFor(OnB, Owner)->HasField(TEXT("note")));
	TestEqual(TEXT("Team A's lease list and its count are the same as before that lease"),
		LeasesShown(*Subsystem, Fixture.A, TEXT("shared-leases-after")), ShownBefore);
	TestNotEqual(TEXT("positive control: the owner's list shows it"),
		LeasesShown(*Subsystem, Owner, TEXT("shared-leases-owner")), ShownBefore);
	TestEqual(TEXT("Team A is refused a lease on an actor label, which names actors in every level"),
		LeaseCall(*Subsystem, Fixture.A, TEXT("acquire"), TEXT("actor:Rock"), TEXT("shared-lease-label")).ErrorCode, Refused);
	TestTrue(TEXT("positive control: Team A leases a folder of its own"),
		LeaseCall(*Subsystem, Fixture.A, TEXT("acquire"), Fixture.TeamA + TEXT("/Leased"), TEXT("shared-lease-own")).bSuccess);
	McpLeases::Release(Fixture.A.Identity, FString());
	TestTrue(TEXT("the owner leases the folder above both teams"),
		McpLeases::Acquire(Owner.Identity, { Fixture.Root }, 60.0, Note, OnRoot, Conflicts));
	const TSharedPtr<FJsonObject> Shown = McpLeases::ToJsonFor(OnRoot, Fixture.A);
	TestTrue(TEXT("Team A is shown a lease over its folder, without holder or note"), Shown.IsValid() &&
		Shown->GetStringField(TEXT("holder")) == TEXT("another caller") && !Shown->HasField(TEXT("note")));
	const FString Why = McpLeases::Refusal(Fixture.A, McpTestFields({ { TEXT("assetPath"), Fixture.TeamA + TEXT("/M_Leased") } }));
	TestTrue(TEXT("Team A's write under that lease is refused, naming neither holder nor note"),
		!Why.IsEmpty() && !Why.Contains(Owner.Identity) && !Why.Contains(Note));
	McpLeases::Release(Owner.Identity, FString());

	// A lease blocks by package however its target is spelled, so a caller held to that one asset is shown it so too.
	FMcpCapabilityPrincipal OneAsset = Fixture.A;
	OneAsset.AllowedPathPrefixes = { Fixture.TeamA + TEXT("/M_One") };
	McpLeases::FLease OnObject;
	TestTrue(TEXT("the owner leases an asset by its object path"),
		McpLeases::Acquire(Owner.Identity, { Fixture.TeamA + TEXT("/M_One.M_One") }, 60.0, Note, OnObject, Conflicts));
	TestTrue(TEXT("a caller held to that asset is shown the lease"), McpLeases::ToJsonFor(OnObject, OneAsset).IsValid());
	OneAsset.AllowedPathPrefixes = { Fixture.TeamA + TEXT("/M_Other") };
	TestFalse(TEXT("and one held to another asset is not"), McpLeases::ToJsonFor(OnObject, OneAsset).IsValid());
	McpLeases::Release(Owner.Identity, FString());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSharedRecipesTest, "EngineWire.PathGate.Shared.Recipes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSharedRecipesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSharedTest;
	const FMcpPathGateFixture Fixture;
	const FMcpCapabilityPrincipal Owner = Unheld(Fixture);

	// The recipe file is every caller's: Team A's run of a recipe leaves it as it was, the owner's stamps it verified.
	const FString RecipeName = TEXT("McpPathGateSharedRecipe") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString RecipeScript = TEXT("(return 1)");
	if (TestTrue(TEXT("the test recipe is written"), McpRecipes::RecipeParts::Store(RecipeName,
		McpTestFields({ { TEXT("name"), RecipeName }, { TEXT("script"), RecipeScript } }))))
	{
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
			McpRecipes::RecipeParts::StampWhenRun(RecipeName, RecipeScript)(true);
		}
		const TSharedPtr<FJsonObject> AfterHeldRun = McpRecipes::Load(RecipeName);
		TestTrue(TEXT("Team A's run of a recipe does not write the recipe file"),
			AfterHeldRun.IsValid() && !AfterHeldRun->HasField(TEXT("verified")));
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(&Owner);
			McpRecipes::RecipeParts::StampWhenRun(RecipeName, RecipeScript)(true);
		}
		const TSharedPtr<FJsonObject> AfterOwnerRun = McpRecipes::Load(RecipeName);
		TestTrue(TEXT("positive control: the owner's run stamps it verified"),
			AfterOwnerRun.IsValid() && AfterOwnerRun->HasField(TEXT("verified")));
		IFileManager::Get().Delete(*McpRecipes::RecipeParts::PathOf(RecipeName));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSharedRollbackTest, "EngineWire.PathGate.Shared.Rollback",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSharedRollbackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSharedTest;
	UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("subsystem"), Subsystem))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FMcpCapabilityPrincipal Owner = Unheld(Fixture);
	UPhysicalMaterial* Theirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_RollbackTheirs"));
	const TMap<FString, TArray<McpSwarm::FAgentLog>> Before = McpSwarm::Logs();
	ON_SCOPE_EXIT { McpSwarm::Logs() = Before; };

	// Team B's own run touched its material; one agent nobody has heard of changed nothing.
	McpSwarm::Logs().Remove(Fixture.B.Identity);
	McpSwarm::FTouched Touched;
	Touched.Object = Theirs;
	Touched.Path = Theirs->GetPathName();
	Touched.Clock = McpSwarm::Now();
	McpSwarm::LogsOf(Fixture.B.Identity).Last().Touched.Add(Touched);

	// Another caller's work is that caller's: Team A is refused whether the agent changed something or not, so the refusal
	// tells it nothing of who has work on record.
	const FMcpCapturedResponse OfB = RollbackCall(*Subsystem, Fixture.A, Fixture.B.Identity, TEXT("pg-rollback-a-of-b"));
	const FMcpCapturedResponse OfNobody = RollbackCall(*Subsystem, Fixture.A, TEXT("scoped:nobody"), TEXT("pg-rollback-a-of-nobody"));
	TestEqual(TEXT("Team A may not roll back Team B's work"), OfB.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("an agent with nothing on record is refused the same way"), OfNobody.ErrorCode, OfB.ErrorCode);
	TestEqual(TEXT("both refusals read the same"), OfNobody.Message, OfB.Message);
	TestFalse(TEXT("the refusal names nothing of Team B's"), OfB.Message.Contains(TEXT("PM_RollbackTheirs")));
	TestTrue(TEXT("Team B's run is still on record"), McpSwarm::Logs().Contains(Fixture.B.Identity));

	// Team A's own run that touched Team B's material (before its paths were narrowed, or as a side effect of its own
	// edit): refused, and the refusal reads the same for one such object or two, so it neither names nor counts them.
	McpSwarm::Logs().Remove(Fixture.A.Identity);
	McpSwarm::LogsOf(Fixture.A.Identity).Last().Touched.Add(Touched);
	const FMcpCapturedResponse Own = RollbackCall(*Subsystem, Fixture.A, FString(), TEXT("pg-rollback-a-own"));
	UPhysicalMaterial* AlsoTheirs = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_RollbackAlsoTheirs"));
	McpSwarm::FTouched Also = Touched;
	Also.Object = AlsoTheirs;
	Also.Path = AlsoTheirs->GetPathName();
	McpSwarm::LogsOf(Fixture.A.Identity).Last().Touched.Add(Also);
	const FMcpCapturedResponse OwnTwo = RollbackCall(*Subsystem, Fixture.A, FString(), TEXT("pg-rollback-a-own-two"));
	TestEqual(TEXT("Team A's own rollback reaching outside is refused"), Own.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("with two such objects too"), OwnTwo.ErrorCode, Own.ErrorCode);
	TestEqual(TEXT("in the same words: what lies outside is not counted"), OwnTwo.Message, Own.Message);
	TestFalse(TEXT("nor counted in a field"), (Own.Result.IsValid() && Own.Result->HasField(TEXT("outsideCount"))) ||
		(OwnTwo.Result.IsValid() && OwnTwo.Result->HasField(TEXT("outsideCount"))));
	TestFalse(TEXT("nor named"), (Own.Result.IsValid() && Own.Result->HasField(TEXT("outside"))) || OwnTwo.Message.Contains(TEXT("PM_Rollback")));

	// Positive control: a caller not held to paths is told which objects lie outside the paths it may use (none here).
	const FMcpCapturedResponse ByOwner = RollbackCall(*Subsystem, Owner, TEXT("scoped:nobody"), TEXT("pg-rollback-owner"));
	TestEqual(TEXT("a caller not held to paths is told an agent with nothing on record"), ByOwner.ErrorCode,
		FString(TEXT("NOTHING_TO_ROLL_BACK")));
	return true;
}

#if MCP_HAS_MOVIE_RENDER_PIPELINE
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSharedRenderTest, "EngineWire.PathGate.Shared.Render",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateSharedRenderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSharedTest;
	const FMcpPathGateFixture Fixture;
	const FMcpCapabilityPrincipal Owner = Unheld(Fixture);

	// The editor runs one render for every caller: a held caller may stop only one its own start_render began.
	UMoviePipelineExecutorBase* Render = NewObject<UMoviePipelinePIEExecutor>();
	const TSharedRef<McpSequenceMovieRender::FRenderWaitState> Wait = MakeShared<McpSequenceMovieRender::FRenderWaitState>();
	bool bTaken = false;
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.B);
		bTaken = McpSequenceMovieRender::TryAcquireRenderStartOwnership(Render, Wait);
	}
	if (TestTrue(TEXT("Team B's start_render takes the render"), bTaken))
	{
		TestFalse(TEXT("Team A may not stop Team B's render"), McpSequenceMovieRender::MayStopRender(&Fixture.A, Render));
		TestTrue(TEXT("positive control: Team B may stop its own"), McpSequenceMovieRender::MayStopRender(&Fixture.B, Render));
		TestTrue(TEXT("positive control: a caller not held to paths may stop it"),
			McpSequenceMovieRender::MayStopRender(&Owner, Render));
		// A cancellation that runs out of time ends the call's wait and leaves the render going.
		McpSequenceMovieRender::DiscardPreparedRenderStart(Render, Wait);
		TestTrue(TEXT("Team B may stop its render once its start_render has answered"),
			McpSequenceMovieRender::MayStopRender(&Fixture.B, Render));
		TestFalse(TEXT("and Team A still may not"), McpSequenceMovieRender::MayStopRender(&Fixture.A, Render));
	}
	TestFalse(TEXT("Team B may not stop a render start_render did not begin (the queue window's)"),
		McpSequenceMovieRender::MayStopRender(&Fixture.B, NewObject<UMoviePipelinePIEExecutor>()));
	return true;
}
#endif
#endif
