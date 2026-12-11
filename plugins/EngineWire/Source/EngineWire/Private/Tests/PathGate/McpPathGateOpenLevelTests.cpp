#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpUndoLedger.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Core/Security/McpWriteBarrier.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateOpenLevelTest, "EngineWire.PathGate.OpenLevel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The level open in the editor as each caller gets it: Team A, held to a folder the open map does not lie in, gets no
// world, none of its actors, no viewport that draws it and no editor window, and its reply says why; a caller held to
// the open map's folder gets the world; an unrestricted caller gets everything.
bool FMcpPathGateOpenLevelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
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
	TestFalse(TEXT("an unrestricted caller sees the editor's windows"), McpHandlerUtils::EditorWindowsWithheld());

	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Fixture.A);
		const uint32 Before = McpHandlerUtils::WorldsWithheld();
		TestNull(TEXT("Team A is not given another folder's open level"), McpHandlerUtils::GetEditorWorld());
		TestNull(TEXT("nor in place of a play session"), McpHandlerUtils::GetPlayOrEditorWorld());
		TestTrue(TEXT("and the withheld world is counted"), McpHandlerUtils::WorldsWithheld() > Before);
		TestEqual(TEXT("none of its actors"), McpHandlerUtils::GetAllLevelActors().Num(), 0);
		TestFalse(TEXT("nor its world context"), McpHandlerUtils::GetEngineWorldContexts().ContainsByPredicate(
			[Open](const FWorldContext* Context) { return Context->World() == Open; }));
		TestNull(TEXT("nor a viewport that draws it"), GetActiveEditorViewportClientForMcp());
		TestTrue(TEXT("nor the editor's own windows"), McpHandlerUtils::EditorWindowsWithheld());
	}
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Own);
		const uint32 Before = McpHandlerUtils::WorldsWithheld();
		TestEqual(TEXT("a caller held to the open map's folder gets the world"), McpHandlerUtils::GetEditorWorld(), Open);
		TestEqual(TEXT("and nothing is counted"), McpHandlerUtils::WorldsWithheld(), Before);
		TestEqual(TEXT("and its viewport"), GetActiveEditorViewportClientForMcp() != nullptr, bHasViewport);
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
			McpHandlerUtils::GetEditorWorld();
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

	TestFalse(TEXT("an unrestricted caller is given the world"), Run(TEXT("open-level-owner"), nullptr));
	return true;
}
#endif
