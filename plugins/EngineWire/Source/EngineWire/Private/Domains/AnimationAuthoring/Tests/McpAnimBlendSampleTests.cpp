// McpAnimBlendSampleTests.cpp: a sample beyond a blend space's axis widens the axis on every engine, though the controller of UE 5.9
// refuses one; on an axis that snaps it goes to the grid; and a sample nobody took is not said to be added.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Animation/BlendSpace.h"
#include "Animation/Skeleton.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Testing/McpIsolatedTest.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnimBlendSampleTest, "EngineWire.Animation.BlendSamples",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAnimBlendSampleTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const FString Walk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
    const UAnimSequence* Clip = LoadObject<UAnimSequence>(nullptr, *Walk, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Clip || !Clip->GetSkeleton())
    {
        AddInfo(TEXT("This engine has no tutorial walk: nothing to place."));
        return true;
    }
    const FString End = FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const auto PathOf = [&End](const TCHAR* Kind) { return FString::Printf(TEXT("/Game/_McpScratch/%s_%s"), Kind, *End); };
    const auto Ask = [](const FString& Fields)
    {
        const FString Id = TEXT("blend-samples-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"save\": false, ") + Fields + TEXT("}")), Payload);
        return McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("animation_physics"), Payload, nullptr); }, false);
    };
    const auto Make = [&](const TCHAR* Action, const TCHAR* Kind)
    {
        const FMcpCapturedResponse Reply = Ask(FString::Printf(TEXT("\"action\": \"%s\", \"name\": \"%s_%s\", \"path\": \"/Game/_McpScratch\", \"skeletonPath\": \"%s\""),
            Action, Kind, *End, *Clip->GetSkeleton()->GetPathName()));
        UBlendSpace* Made = FindObject<UBlendSpace>(nullptr, *FString::Printf(TEXT("%s.%s_%s"), *PathOf(Kind), Kind, *End));
        TestTrue(FString::Printf(TEXT("%s makes one (%s)"), Action, *Reply.Message), Reply.bSuccess && Made);
        return Made;
    };
    const auto Place = [&](const TCHAR* Action, const TCHAR* Kind, const TCHAR* Where)
    {
        return Ask(FString::Printf(TEXT("\"action\": \"%s\", \"assetPath\": \"%s\", \"animationPath\": \"%s\", %s"), Action, *PathOf(Kind), *Walk, Where));
    };

    UBlendSpace* Two = Make(TEXT("create_blend_space_2d"), TEXT("BS_Two")); // direction -180 to 180, speed 0 to 600
    UBlendSpace* One = Make(TEXT("create_blend_space_1d"), TEXT("BS_One"));
    UBlendSpace* Aim = Make(TEXT("create_aim_offset"), TEXT("AO_Aim"));
    if (!Two || !One || !Aim)
    {
        return false;
    }
    const FMcpCapturedResponse Far = Place(TEXT("add_blend_sample"), TEXT("BS_Two"), TEXT("\"sampleValue\": {\"x\": 0, \"y\": 3000.3}"));
    TestTrue(FString::Printf(TEXT("a clip five times as fast as the axis goes is placed, and the axis reaches it (%s; to %g)"), *Far.Message, Two->GetBlendParameter(1).Max),
             Far.bSuccess && Two->GetNumberOfBlendSamples() == 1 && Two->GetBlendParameter(1).Max >= 3000.0f && FMath::IsNearlyEqual(Two->GetBlendSample(0).SampleValue.Y, 3000.3, 0.01));
    const FMcpCapturedResponse Again = Place(TEXT("add_blend_sample"), TEXT("BS_Two"), TEXT("\"sampleValue\": {\"x\": 0, \"y\": 3000.3}"));
    TestTrue(FString::Printf(TEXT("a second one at its place is refused (%s)"), *Again.Message), !Again.bSuccess && Again.ErrorCode == TEXT("SAMPLE_REJECTED") && Two->GetNumberOfBlendSamples() == 1);
    const FMcpCapturedResponse Hidden = Place(TEXT("add_blend_sample"), TEXT("BS_One"), TEXT("\"sampleValue\": [900, 5]"));
    TestTrue(FString::Printf(TEXT("the one axis takes the first of two numbers (%s)"), *Hidden.Message), Hidden.bSuccess && One->GetNumberOfBlendSamples() == 1 && One->GetBlendSample(0).SampleValue.Equals(FVector(900.0, 0.0, 0.0), 0.01));

    FBlendParameter* const Axes = CastFieldChecked<FStructProperty>(UBlendSpace::StaticClass()->FindPropertyByName(TEXT("BlendParameters")))->ContainerPtrToValuePtr<FBlendParameter>(Two);
    Axes[0].bSnapToGrid = true;
    const double Step = Axes[0].GetGridSize();
    const FMcpCapturedResponse Snapped = Place(TEXT("add_blend_sample"), TEXT("BS_Two"), *FString::Printf(TEXT("\"sampleValue\": {\"x\": %g, \"y\": 100}"), 0.6 * Step));
    TestTrue(FString::Printf(TEXT("on an axis that snaps it goes to the grid, and the answer says where (%s)"), *Snapped.Message),
             Snapped.bSuccess && Two->GetNumberOfBlendSamples() == 2 && FMath::IsNearlyEqual(Two->GetBlendSample(1).SampleValue.X, Step, 0.01) && Snapped.Message.Contains(FString::Printf(TEXT("(%g, 100)"), Step)));

    const FMcpCapturedResponse Pose = Place(TEXT("add_aim_offset_sample"), TEXT("BS_Two"), TEXT("\"yaw\": 0, \"pitch\": 5000"));
    TestTrue(FString::Printf(TEXT("a pose beyond the axis is placed as well (%s)"), *Pose.Message), Pose.bSuccess && Two->GetNumberOfBlendSamples() == 3 && Two->GetBlendParameter(1).Max >= 5000.0f);
    const FMcpCapturedResponse Unfit = Place(TEXT("add_aim_offset_sample"), TEXT("AO_Aim"), TEXT("\"yaw\": 0, \"pitch\": 0"));
    TestTrue(FString::Printf(TEXT("a walk is no aim pose, and nobody says it was added (%s)"), *Unfit.Message), !Unfit.bSuccess && Unfit.ErrorCode == TEXT("SAMPLE_REJECTED") && Aim->GetNumberOfBlendSamples() == 0);

    GEditor->ResetTransaction(FText::FromString(TEXT("blend samples test")));
    for (const TCHAR* Kind : {TEXT("BS_Two"), TEXT("BS_One"), TEXT("AO_Aim")})
    {
        McpSafeOperations::McpDeleteAssetAndFile(FString::Printf(TEXT("%s.%s_%s"), *PathOf(Kind), Kind, *End));
    }
    return true;
}
#endif
