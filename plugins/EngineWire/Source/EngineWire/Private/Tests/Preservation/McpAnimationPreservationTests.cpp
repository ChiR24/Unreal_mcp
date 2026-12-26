// McpAnimationPreservationTests.cpp — an animation call that is refused leaves what was there: a track with one bad key is
// not written, a blend tree of something that is no clip rewires nothing, and a missing clip stops the whole retarget.

#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AnimGraphNode_Root.h"
#include "AnimGraphNode_TwoWayBlend.h"
#include "Animation/AnimBlueprint.h"
#include "Animation/AnimBlueprintGeneratedClass.h"
#include "Animation/AnimInstance.h"
#include "Animation/Skeleton.h"
#include "Domains/Animation/Assets/McpAnimProceduralTracks.h"
#include "Domains/Animation/McpAnimActionContext.h"
#include "Domains/Animation/McpAnimActionDecls.h"
#include "Domains/Animation/Rigging/McpAnimRetargetPipeline.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphSchema.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveMalformedKeys, "EngineWire.Preservation.MalformedKeys", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveMalformedKeys::RunTest(const FString&)
{
    const auto Valid = [](const TCHAR* Text) {
        TSharedPtr<FJsonObject> Track;
        return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text)), Track) &&
            McpAnimationHandlers::McpValidBoneKeys({MakeShared<FJsonValueObject>(Track)}, 5);
    };
    TestTrue(TEXT("endpoint retained"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":5,"location":{"x":2}}]})")));
    TestFalse(TEXT("out of range"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":6,"location":{"x":2}}]})")));
    TestFalse(TEXT("a bad key cancels the track"), Valid(TEXT(R"({"boneName":"root","frames":[{"frame":1,"location":{"x":2}},{"frame":2}]})")));
    TestFalse(TEXT("missing bone"), Valid(TEXT(R"({"frames":[{"frame":1,"location":{"x":2}}]})")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveBlendRoot, "EngineWire.Preservation.BlendRoot", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveBlendRoot::RunTest(const FString&)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UAnimBlueprint* BP = Cast<UAnimBlueprint>(FKismetEditorUtilities::CreateBlueprint(UAnimInstance::StaticClass(), GetTransientPackage(),
        MakeUniqueObjectName(GetTransientPackage(), UAnimBlueprint::StaticClass(), TEXT("ABP_McpKeepRoot")), BPTYPE_Normal,
        UAnimBlueprint::StaticClass(), UAnimBlueprintGeneratedClass::StaticClass()));
    UEdGraph* Graph = BP ? McpAnimationAuthoring::GetAnimGraphFromBlueprint(BP) : nullptr;
    if (!TestNotNull(TEXT("real animation graph"), Graph)) return false;
    ON_SCOPE_EXIT { McpLetGoBlueprint(BP); };
    UEdGraphPin* Root = nullptr;
    for (UEdGraphNode* Node : Graph->Nodes) if (Node && Node->IsA<UAnimGraphNode_Root>()) Root = Node->FindPin(TEXT("Result"), EGPD_Input);
    FGraphNodeCreator<UAnimGraphNode_TwoWayBlend> Creator(*Graph);
    auto* Existing = Creator.CreateNode();
    Creator.Finalize();
    UEdGraphPin* Pose = Existing->FindPin(TEXT("Pose"), EGPD_Output);
    if (!TestTrue(TEXT("existing output"), Pose && Root && Graph->GetSchema()->TryCreateConnection(Pose, Root))) return false;
    const int32 Count = Graph->Nodes.Num();
    const auto Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("blueprintPath"), BP->GetPathName());
    Payload->SetArrayField(TEXT("animations"), {MakeShared<FJsonValueString>(BP->GetPathName())});
    bool bOk = true;
    FString Message, Code;
    const FString Id = FGuid::NewGuid().ToString();
    TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
    McpAnimationHandlers::FActionContext Call{*GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, nullptr, Result, bOk, Message, Code, {}};
    McpAnimationHandlers::HandleAnimationCreateBlendTreeAction(Call, Payload);
    TestEqual(TEXT("a non-clip is refused before rewiring"), Code, FString(TEXT("INVALID_ANIMATION")));
    TestTrue(TEXT("root and nodes unchanged"), !bOk && Graph->Nodes.Num() == Count && Root->LinkedTo.Num() == 1 && Root->LinkedTo.Contains(Pose));
    return true;
}

#if MCP_HAS_IKRIG_PIPELINE && MCP_HAS_IKRETARGET_BATCH_INPUTS
#include "RetargetEditor/IKRetargetBatchOperation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveRetargetInputs, "EngineWire.Preservation.RetargetInputs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveRetargetInputs::RunTest(const FString&)
{
    FIKRetargetBatchOperationInputs Inputs;
    FString Why;
    const FString Missing = TEXT("/Game/Missing_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const TArray<TSharedPtr<FJsonValue>> Paths{MakeShared<FJsonValueString>(Missing)};
    TestFalse(TEXT("a missing clip refuses the batch"), McpAnimationHandlers::RetargetSources(Paths, NewObject<USkeleton>(), Inputs, Why));
    TestTrue(TEXT("no partial inputs carried into rig creation"), Inputs.AssetsToRetarget.IsEmpty() && Why.Contains(Missing));
    return true;
}
#endif
#endif
