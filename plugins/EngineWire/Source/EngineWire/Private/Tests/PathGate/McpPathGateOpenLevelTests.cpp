#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Domains/Navigation/McpNavProbeWorld.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "PreviewScene.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateOpenLevelTest, "EngineWire.PathGate.OpenLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateOpenLevel
{
// Whether Read withheld something the reply would be told of.
template <typename FRead>
bool Counted(FRead&& Read)
{
	const uint32 Before = McpHandlerUtils::WorldsWithheld();
	Read();
	return McpHandlerUtils::WorldsWithheld() != Before;
}

bool HasContextOf(const UWorld* World)
{
	return McpHandlerUtils::GetEngineWorldContexts().ContainsByPredicate([World](const FWorldContext* Context) { return Context->World() == World; });
}

// Every getter of McpHandlerUtilsWorlds, as handlers call them.
void ReadEveryWorld()
{
	McpHandlerUtils::GetEditorWorld();
	McpHandlerUtils::GetPlayWorld();
	McpHandlerUtils::GetPlayOrEditorWorld();
	McpHandlerUtils::GetEngineWorldContexts();
	McpHandlerUtils::GetAllLevelActors();
	McpHandlerUtils::GetSelectedActors();
	McpHandlerUtils::GetLevelEditingViewportClient(true);
	McpHandlerUtils::GetLevelViewportClients();
	McpHandlerUtils::GetActiveViewport();
	McpHandlerUtils::GetPlayViewport();
	GetActiveEditorViewportClientForMcp();
}
} // namespace McpPathGateOpenLevel

// The level open in the editor as each caller gets it: Team A, held to a folder the open map does not lie in, gets no
// world, none of its actors, no viewport that draws it and no editor window, and its reply says why; a caller held to
// the open map's folder gets the world, its viewports and its context as an unrestricted caller does, and is told of
// nothing withheld while a preview world (an asset editor's, a thumbnail's) and a navigation probe's world live beside
// it; an unrestricted caller gets everything.
bool FMcpPathGateOpenLevelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateOpenLevel;
	UWorld* Open = McpHandlerUtils::GetEditorWorld();
	if (!GEditor || !Open)
	{
		AddError(TEXT("No editor world; the open level cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName())};
	const bool bHasViewport = GetActiveEditorViewportClientForMcp() != nullptr;
	const int32 LevelViewports = GEditor->GetLevelViewportClients().Num();
	TestFalse(TEXT("an unrestricted caller sees the editor's windows"), McpHandlerUtils::EditorWindowsWithheld());

	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		TestTrue(TEXT("Team A is not given another folder's open level, and it is counted"),
			Counted([&] { TestNull(TEXT("the editor world"), McpHandlerUtils::GetEditorWorld()); }));
		TestTrue(TEXT("nor in place of a play session"), Counted([&] { TestNull(TEXT("play or editor"), McpHandlerUtils::GetPlayOrEditorWorld()); }));
		TestTrue(TEXT("nor its actors"), Counted([&] { TestEqual(TEXT("actors"), McpHandlerUtils::GetAllLevelActors().Num(), 0); }));
		TestTrue(TEXT("nor its world context"), Counted([&] { TestFalse(TEXT("context"), HasContextOf(Open)); }));
		// Each level viewport draws the open level: none is given, and one withheld is counted.
		TestEqual(TEXT("nor a viewport that draws it, counted when there is one"),
			Counted([&] { TestEqual(TEXT("viewports"), McpHandlerUtils::GetLevelViewportClients().Num(), 0); }), LevelViewports > 0);
		TestEqual(TEXT("nor the active one"), Counted([&] { TestNull(TEXT("active"), GetActiveEditorViewportClientForMcp()); }), bHasViewport);
		TestTrue(TEXT("nor the editor's own windows"), McpHandlerUtils::EditorWindowsWithheld());
	}
	{
		// A preview world lives in /Engine/Transient whoever's asset it shows: withheld, never counted as the level.
		// So does a navigation probe's, which is an editor world with a context of its own, as the open level is.
		FPreviewScene Preview;
		UWorld* Probe = McpNavProbe::OpenWorld();
		ON_SCOPE_EXIT { McpNavProbe::CloseWorld(Probe); };
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Own);
		TestFalse(TEXT("a caller held to the open map's folder is told of nothing withheld, a preview and a probe alive beside it"),
			Counted([] { ReadEveryWorld(); }));
		TestEqual(TEXT("it gets the world"), McpHandlerUtils::GetEditorWorld(), Open);
		TestTrue(TEXT("and its context"), HasContextOf(Open));
		TestFalse(TEXT("but not the preview's"), HasContextOf(Preview.GetWorld()));
		TestNotNull(TEXT("a navigation probe's world"), Probe);
		TestFalse(TEXT("nor the probe's"), HasContextOf(Probe));
		TestEqual(TEXT("every level viewport"), McpHandlerUtils::GetLevelViewportClients().Num(), LevelViewports);
		TestEqual(TEXT("and the active one"), GetActiveEditorViewportClientForMcp() != nullptr, bHasViewport);
	}

	// A request bracket as a dispatch opens one, and what the reply funnel reads of the request's record before it forgets
	// it: a failure for want of the world becomes a refusal that says why, a success says it in its warnings, and an
	// unrestricted caller's reply is left as it is.
	const auto Run = [](const FString& Id, const FMcpCapabilityPrincipal* Caller)
	{
		McpPrequeueGate::RememberRequestPrincipal(Id, Caller ? *Caller : FMcpCapabilityPrincipal());
		McpUndoLedger::Begin(Id);
		{
			const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
			const McpWriteBarrier::FScope Barrier(Id);
			ReadEveryWorld();
		}
		McpUndoLedger::Flush();
		McpUndoLedger::End();
		const bool bWithheld = McpPrequeueGate::IsRequestWithheld(Id);
		McpPrequeueGate::ForgetRequestPrincipal(Id);
		return bWithheld;
	};
	FString Message = TEXT("No editor world available");
	FString Code = TEXT("NO_WORLD");
	TestTrue(TEXT("a failure is explained"), Run(TEXT("open-level-failed"), &Fixture.A));
	McpWriteBarrier::ExplainWithheld(false, Message, Code, nullptr);
	TestEqual(TEXT("as a path refusal"), Code, FString(TEXT("PATH_NOT_PERMITTED")));
	TestEqual(TEXT("after the handler's own words, as a sentence"), Message,
		FString(TEXT("No editor world available. ")) + McpHandlerUtils::WithheldEditorMessage);
	TestFalse(TEXT("once: the mark ends with its request"), McpPrequeueGate::IsRequestWithheld(TEXT("open-level-failed")));

	// A failure the world may not explain (content the caller named) keeps its code, and is told what was withheld.
	Message = TEXT("Asset not found: /Game/TeamA/Missing");
	Code = TEXT("ASSET_NOT_FOUND");
	TestTrue(TEXT("an unrelated failure is explained"), Run(TEXT("open-level-unrelated"), &Fixture.A));
	McpWriteBarrier::ExplainWithheld(false, Message, Code, nullptr);
	TestEqual(TEXT("and keeps its own code"), Code, FString(TEXT("ASSET_NOT_FOUND")));
	TestEqual(TEXT("with the reason after its own words"), Message,
		FString(TEXT("Asset not found: /Game/TeamA/Missing. ")) + McpHandlerUtils::WithheldEditorMessage);

	const TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
	TestTrue(TEXT("a success is explained"), Run(TEXT("open-level-worked"), &Fixture.A));
	McpWriteBarrier::ExplainWithheld(true, Message, Code, Result);
	TestTrue(TEXT("in its warnings"), Result->HasField(TEXT("warnings")));

	// The caller whose level is open, an asset editor's preview alive: nothing is withheld from it.
	{
		FPreviewScene Preview;
		TestFalse(TEXT("the open level's own caller is told nothing"), Run(TEXT("open-level-own"), &Own));
	}

	TestFalse(TEXT("an unrestricted caller is given the world"), Run(TEXT("open-level-owner"), nullptr));
	return true;
}
#endif
