#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "K2Node_Event.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateLogpointCountTest, "EngineWire.PathGate.LogpointCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateLogpointCount
{
// inspect Action as Caller (null: the owner), on Blueprint's BeginPlay node when Blueprint is given, its reply as the
// handler sent it.
FMcpCapturedResponse Marks(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Action,
	const UBlueprint* Blueprint, const FString& NodeId, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), Action);
	if (Blueprint)
	{
		Body->SetStringField(TEXT("blueprintPath"), Blueprint->GetOutermost()->GetName());
		const TArray<TSharedPtr<FJsonValue>> Ids = {MakeShared<FJsonValueString>(NodeId)};
		Body->SetArrayField(TEXT("nodeIds"), Ids);
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("inspect"), Body, nullptr); }, false);
}

// The reply whole: its message and every field, as one string to search.
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// An actor Blueprint of Folder's team, never saved, and the id of the BeginPlay event in its event graph.
UBlueprint* BlueprintWithEvent(FMcpPathGateFixture& Fixture, const FString& Folder, const FString& Name, FString& OutNodeId)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Name);
	UBlueprint* Blueprint = Package ? FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, *Name, BPTYPE_Normal,
		UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass()) : nullptr;
	UEdGraph* Events = Blueprint ? FBlueprintEditorUtils::FindEventGraph(Blueprint) : nullptr;
	if (!Events)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	Fixture.Keep(Blueprint);
	UK2Node_Event* BeginPlay = nullptr;
	for (UEdGraphNode* Node : Events->Nodes)
	{
		UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
		BeginPlay = Event && Event->EventReference.GetMemberName() == TEXT("ReceiveBeginPlay") ? Event : BeginPlay;
	}
	int32 Y = 0;
	BeginPlay = BeginPlay ? BeginPlay : FKismetEditorUtilities::AddDefaultEventNode(Blueprint, Events, TEXT("ReceiveBeginPlay"), AActor::StaticClass(), Y);
	OutNodeId = BeginPlay ? BeginPlay->NodeGuid.ToString() : FString();
	return BeginPlay ? Blueprint : nullptr;
}
} // namespace McpPathGateLogpointCount

// Team A marks a node of its own Blueprint while Team B's two Blueprints carry 0 and then 2 marks. The marks are kept for
// every caller in one list, and setting, reading and clearing them counted the whole list, so Team A learned how many
// marks Team B had set, and a clear with no blueprintPath cleared Team B's too. Now Team A is told of, counts and clears
// only the marks on its own Blueprints, the same words whatever Team B has marked, and Team B's marks stay.
bool FMcpPathGateLogpointCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateLogpointCount;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!Bridge)
	{
		AddError(TEXT("No editor subsystem; the logpoint counts cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	const FString Tag = Fixture.Root.Right(8);
	FString OursNode;
	FString TheirsOneNode;
	FString TheirsTwoNode;
	UBlueprint* Ours = BlueprintWithEvent(Fixture, Fixture.TeamA, TEXT("BP_LogOurs") + Tag, OursNode);
	UBlueprint* TheirsOne = BlueprintWithEvent(Fixture, Fixture.TeamB, TEXT("BP_LogTheirsOne") + Tag, TheirsOneNode);
	UBlueprint* TheirsTwo = BlueprintWithEvent(Fixture, Fixture.TeamB, TEXT("BP_LogTheirsTwo") + Tag, TheirsTwoNode);
	if (!TestTrue(TEXT("a Blueprint with a BeginPlay node of each team's"), Ours && TheirsOne && TheirsTwo))
	{
		return false;
	}

	const FMcpCapturedResponse SetAlone = Marks(*Bridge, &Fixture.A, TEXT("set_logpoints"), Ours, OursNode, TEXT("path-gate-logpoint-set-alone"));
	const FMcpCapturedResponse ReadAlone = Marks(*Bridge, &Fixture.A, TEXT("read_logpoints"), nullptr, FString(), TEXT("path-gate-logpoint-read-alone"));
	Marks(*Bridge, nullptr, TEXT("set_logpoints"), TheirsOne, TheirsOneNode, TEXT("path-gate-logpoint-set-theirs-one"));
	Marks(*Bridge, nullptr, TEXT("set_logpoints"), TheirsTwo, TheirsTwoNode, TEXT("path-gate-logpoint-set-theirs-two"));
	const FMcpCapturedResponse SetBeside = Marks(*Bridge, &Fixture.A, TEXT("set_logpoints"), Ours, OursNode, TEXT("path-gate-logpoint-set-beside"));
	const FMcpCapturedResponse ReadBeside = Marks(*Bridge, &Fixture.A, TEXT("read_logpoints"), nullptr, FString(), TEXT("path-gate-logpoint-read-beside"));
	const FMcpCapturedResponse Cleared = Marks(*Bridge, &Fixture.A, TEXT("clear_logpoints"), nullptr, FString(), TEXT("path-gate-logpoint-clear"));
	const FMcpCapturedResponse TheirsLeft = Marks(*Bridge, nullptr, TEXT("read_logpoints"), TheirsOne, TheirsOneNode, TEXT("path-gate-logpoint-theirs-left"));

	TestTrue(TEXT("Team A marks its own node"), SetAlone.bCaptured && SetAlone.bSuccess);
	TestTrue(TEXT("counted alone"), SetAlone.Message.StartsWith(TEXT("1 node(s) marked; 1 mark(s) in all.")));
	TestEqual(TEXT("the same with two of Team B's marks set"), SetBeside.Message, SetAlone.Message);
	TestEqual(TEXT("Team A reads its one mark"), ReadAlone.Message, FString(TEXT("1 mark(s) read.")));
	TestEqual(TEXT("the same with Team B's beside it"), ReadBeside.Message, ReadAlone.Message);
	TestFalse(TEXT("naming nothing of Team B's"), Whole(ReadBeside).Contains(TEXT("BP_LogTheirs")) || Whole(ReadBeside).Contains(TEXT("TeamB")));
	TestEqual(TEXT("a clear with no Blueprint clears Team A's own, none left it is told of"), Cleared.Message, FString(TEXT("1 mark(s) cleared, 0 left.")));
	TestEqual(TEXT("Team B's marks are kept"), TheirsLeft.Message, FString(TEXT("1 mark(s) read.")));

	Marks(*Bridge, nullptr, TEXT("clear_logpoints"), TheirsOne, TheirsOneNode, TEXT("path-gate-logpoint-clear-one"));
	Marks(*Bridge, nullptr, TEXT("clear_logpoints"), TheirsTwo, TheirsTwoNode, TEXT("path-gate-logpoint-clear-two"));
	return true;
}
#endif
