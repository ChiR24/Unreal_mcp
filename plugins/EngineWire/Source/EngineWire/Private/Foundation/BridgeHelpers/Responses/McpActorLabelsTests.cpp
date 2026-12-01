// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpActorLabelsTest, "EngineWire.Foundation.ActorLabels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpActorLabelsTest::RunTest(const FString&)
{
	UWorld* World = McpHandlerUtils::GetEditorWorld();
	if (!TestNotNull(TEXT("an editor world"), World))
	{
		return false;
	}
	// All in one frame, as a reply naming many actors is: the count kept between names must follow each change.
	const FString Label = TEXT("McpLabelProbe_") + FGuid::NewGuid().ToString();
	AActor* A = World->SpawnActor<AActor>();
	AActor* B = World->SpawnActor<AActor>();
	A->SetActorLabel(Label);
	TestEqual(TEXT("a label of its own names the actor"), McpActorRef(A), Label);
	B->SetActorLabel(Label.ToUpper());
	TestEqual(TEXT("a label another actor shares, in any case, gives the object name"), McpActorRef(A), A->GetName());
	TestEqual(TEXT("for both actors"), McpActorRef(B), B->GetName());
	B->SetActorLabel(Label + TEXT("_B"));
	TestEqual(TEXT("relabelling the other frees the label"), McpActorRef(A), Label);
	TestEqual(TEXT("and the new label is the other's own"), McpActorRef(B), Label + TEXT("_B"));
	AActor* C = World->SpawnActor<AActor>();
	C->SetActorLabel(Label);
	TestEqual(TEXT("an actor spawned with the label makes it shared"), McpActorRef(A), A->GetName());
	World->EditorDestroyActor(C, false);
	TestEqual(TEXT("deleting it frees the label"), McpActorRef(A), Label);
	World->EditorDestroyActor(A, false);
	World->EditorDestroyActor(B, false);
	return true;
}
#endif
