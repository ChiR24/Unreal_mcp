// McpAnimPoseReadTests.cpp — get_animation_info's times: where a walking figure's hand and foot are, read from the animation alone.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAnimPoseReadTest, "EngineWire.Animation.PosesAtTimes",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAnimPoseReadTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Walk = TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/Tutorial_Walk_Fwd.Tutorial_Walk_Fwd");
    UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *Walk, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Sequence)
    {
        AddInfo(TEXT("This engine has no tutorial walk: nothing to read."));
        return true;
    }
    const auto Ask = [&Walk](const TCHAR* Fields, const TCHAR* Action = TEXT("get_animation_info"))
    {
        const FString Id = TEXT("poses-at-times-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(TEXT(R"({"action": "%s", "assetPath": "%s"%s})"), Action, *Walk, Fields)), Payload);
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("animation_physics"), Payload, nullptr);
        }, false);
    };
    // The place of a bone in one of the poses; far away when the reply has none.
    const auto PlaceOf = [](const FMcpCapturedResponse& Reply, int32 Pose, const TCHAR* Bone)
    {
        const TArray<TSharedPtr<FJsonValue>>* Poses = nullptr;
        const TSharedPtr<FJsonObject>*Bones = nullptr, *Place = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* At = nullptr;
        return Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("poses"), Poses) && Poses->IsValidIndex(Pose) &&
                       (*Poses)[Pose]->AsObject()->TryGetObjectField(TEXT("bones"), Bones) && (*Bones)->TryGetObjectField(Bone, Place) &&
                       (*Place)->TryGetArrayField(TEXT("location"), At) && At->Num() == 3
                   ? FVector((*At)[0]->AsNumber(), (*At)[1]->AsNumber(), (*At)[2]->AsNumber()) : FVector(1e9);
    };
    const FMcpCapturedResponse Two = Ask(TEXT(R"(, "times": [0, 0.5], "boneNames": ["foot_l", "hand_r"])"));
    TestTrue(FString::Printf(TEXT("two times are read (%s)"), *Two.Message), Two.bSuccess);
    const FVector Foot = PlaceOf(Two, 0, TEXT("foot_l")), Later = PlaceOf(Two, 1, TEXT("foot_l")), Hand = PlaceOf(Two, 0, TEXT("hand_r"));
    TestTrue(FString::Printf(TEXT("the foot is near the ground (%s)"), *Foot.ToString()), Foot.Z > -5.0 && Foot.Z < 60.0);
    TestTrue(FString::Printf(TEXT("the hand well above it (%s)"), *Hand.ToString()), Hand.Z > Foot.Z + 30.0 && Hand.Z < 200.0);
    TestTrue(FString::Printf(TEXT("and half a second later the foot has moved (%s)"), *Later.ToString()), Later.Z < 60.0 && FVector::Dist(Foot, Later) > 5.0);
    // The turn between the first and the last frame, and how far the root goes, as analyze_animation answers them.
    const auto Seam = [&Ask]
    {
        const FMcpCapturedResponse Reply = Ask(TEXT(""), TEXT("analyze_animation"));
        const TSharedPtr<FJsonObject>*Loop = nullptr, *Root = nullptr;
        return Reply.Result.IsValid() && Reply.Result->TryGetObjectField(TEXT("loop"), Loop) && Reply.Result->TryGetObjectField(TEXT("rootMotion"), Root)
                   ? FVector2D((*Loop)->GetNumberField(TEXT("rotationError")), (*Root)->GetArrayField(TEXT("displacement"))[1]->AsNumber()) : FVector2D(-1.0);
    };
    const FVector2D Before = Seam();
    // An animation whose keys are counted at another rate than its source's is the same movement at the same seconds.
    if (const FIntProperty* Keys = FindFProperty<FIntProperty>(UAnimSequence::StaticClass(), TEXT("NumberOfSampledKeys")))
    {
        int32& KeyCount = *Keys->ContainerPtrToValuePtr<int32>(Sequence);
        const int32 OriginalCount = KeyCount;
        ON_SCOPE_EXIT { KeyCount = OriginalCount; };
        KeyCount = 4;
        const FVector Same = PlaceOf(Ask(TEXT(R"(, "times": [0, 0.5], "boneNames": ["foot_l"])")), 1, TEXT("foot_l"));
        TestTrue(FString::Printf(TEXT("the foot is there whatever the keys' rate (%s)"), *Same.ToString()), FVector::Dist(Same, Later) < 0.1);
        TestTrue(FString::Printf(TEXT("and its last frame is its last (%s, %s)"), *Before.ToString(), *Seam().ToString()), Before.X >= 0.0 && Seam().Equals(Before, 0.11));
    }
    const FMcpCapturedResponse Whole = Ask(TEXT(R"(, "times": [99])"));
    TestTrue(TEXT("a time past the end is its last frame, and no names are all bones"), Whole.bSuccess && PlaceOf(Whole, 0, TEXT("head")).Z < 250.0 && PlaceOf(Whole, 0, TEXT("foot_r")).Z < 100.0);
    const FMcpCapturedResponse None = Ask(TEXT(R"(, "times": [0], "boneNames": ["Hand_Of_Nobody"])"));
    TestTrue(FString::Printf(TEXT("a bone it has not got is refused (%s)"), *None.Message), !None.bSuccess && None.ErrorCode == TEXT("BONE_NOT_FOUND"));
    TestTrue(TEXT("no time asked, no poses"), !Ask(TEXT("")).Result->HasField(TEXT("poses")));
    return true;
}
#endif
