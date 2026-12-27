// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpActorLabelsTest, "EngineWire.Foundation.ActorLabels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpActorLabelsTest::RunTest(const FString&)
{
	if (!McpRequireIsolatedTest(*this)) return false;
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
	B->SetActorLabel(A->GetName());
	TestNull(TEXT("a name shared with a label is ambiguous"), FindActorByNameInWorldForMcp(World, A->GetName(), true));
	TestTrue(TEXT("the returned identity is unique"), FindActorByNameInWorldForMcp(World, McpActorRef(B), true) == B);
	TestTrue(TEXT("the path is exact"), FindActorByNameInWorldForMcp(World, A->GetPathName(), true) == A);
	TestTrue(TEXT("in any case"), FindActorByNameInWorldForMcp(World, A->GetPathName().ToUpper(), true) == A);
	TestTrue(TEXT("and so is a name"), FindActorByNameInWorldForMcp(World, B->GetName().ToUpper(), true) == B);
	TestNull(TEXT("a name longer than any the engine keeps is nobody's"), FindActorByNameInWorldForMcp(World, FString::ChrN(NAME_SIZE + 1, TEXT('x')), true));
	World->EditorDestroyActor(A, false);
	World->EditorDestroyActor(B, false);
	return true;
}
#endif
