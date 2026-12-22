#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/AnimationAuthoring/McpAnimSupport.h"
#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Combat/McpCombatPrivate.h"
#include "Editor.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// An edit writes what the call sent and keeps the rest: a value left out was written as its default over a tuned one, and
// the reply said success.

namespace McpEditKeepsTestCases
{
TSharedPtr<FJsonObject> Json(const FString& Text)
{
    TSharedPtr<FJsonObject> Object;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
    return Object;
}

// Folder's packages dropped and its files deleted. The name carries a GUID, so nothing but the test's own is in it.
void Discard(const FString& Folder, std::initializer_list<const TCHAR*> Names)
{
    for (const TCHAR* Name : Names)
    {
        if (UPackage* Package = FindPackage(nullptr, *(Folder / Name)))
        {
            Package->SetDirtyFlag(false);
            Package->MarkAsGarbage();
        }
    }
    IFileManager::Get().DeleteDirectory(*FPackageName::LongPackageNameToFilename(Folder), false, true);
}

FString NewFolder(const TCHAR* Root)
{
    return FString(Root) / TEXT("McpEditKeeps_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpOcclusionKeepsValuesTest, "EngineWire.Property.EditKeeps.Occlusion",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpOcclusionKeepsValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = McpEditKeepsTestCases::NewFolder(TEXT("/Temp"));
    ON_SCOPE_EXIT { McpEditKeepsTestCases::Discard(Folder, {TEXT("SA_Hall")}); };
    USoundAttenuation* Hall = NewObject<USoundAttenuation>(CreatePackage(*(Folder / TEXT("SA_Hall"))), TEXT("SA_Hall"), RF_Public | RF_Standalone);
    const FSoundAttenuationSettings& Now = Hall->Attenuation;
    const auto Ask = [this, &Folder](const TCHAR* Values)
    {
        const TSharedPtr<FJsonObject> Payload = McpEditKeepsTestCases::Json(Values);
        Payload->SetStringField(TEXT("soundPath"), Folder / TEXT("SA_Hall"));
        Payload->SetBoolField(TEXT("save"), false);
        const FString Id = TEXT("edit-keeps-occlusion");
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&]
        {
            McpAudioHandlers::HandleSpatialActions(GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, TEXT("set_audio_occlusion"), Payload, nullptr);
        }, false);
        TestTrue(FString::Printf(TEXT("%s is taken (%s)"), Values, *Reply.Message), Reply.bSuccess);
    };

    Ask(TEXT("{}"));
    TestTrue(TEXT("switched on over the engine's inaudible values it starts at half of each"),
             Now.bEnableOcclusion && Now.OcclusionVolumeAttenuation == 0.5f && Now.OcclusionLowPassFilterFrequency == 10000.0f);
    Ask(TEXT(R"({"occlusionVolumeScale": 1, "occlusionFilterScale": 1})"));
    Ask(TEXT(R"({"occlusionInterpolationTime": 1})"));
    TestTrue(TEXT("while it is on, scales set to 1 on purpose stay 1"),
             Now.OcclusionVolumeAttenuation == 1.0f && Now.OcclusionLowPassFilterFrequency == 20000.0f && Now.OcclusionInterpolationTime == 1.0f);
    Ask(TEXT(R"({"occlusionVolumeScale": 0.25, "occlusionFilterScale": 0.125, "occlusionInterpolationTime": 2})"));
    Ask(TEXT(R"({"enable": false})"));
    TestFalse(TEXT("switched off"), Now.bEnableOcclusion);
    Ask(TEXT(R"({"occlusionInterpolationTime": 3})"));
    TestTrue(TEXT("the volume, the filter and the time sent last are kept"),
             Now.OcclusionVolumeAttenuation == 0.25f && Now.OcclusionLowPassFilterFrequency == 2500.0f && Now.OcclusionInterpolationTime == 3.0f);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpClipKeepsValuesTest, "EngineWire.Property.EditKeeps.Clip",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpClipKeepsValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpAnimationAuthoring;
    const FString Folder = McpEditKeepsTestCases::NewFolder(TEXT("/Temp"));
    ON_SCOPE_EXIT { McpEditKeepsTestCases::Discard(Folder, {TEXT("A_Clip"), TEXT("A_Other")}); };
    const auto Ask = [&Folder](const TCHAR* Action, const TCHAR* Values)
    {
        const TSharedPtr<FJsonObject> Params = McpEditKeepsTestCases::Json(Values);
        Params->SetStringField(TEXT("assetPath"), Folder / TEXT("A_Clip"));
        Params->SetBoolField(TEXT("save"), false);
        const TSharedPtr<FJsonObject> Reply = HandleSequenceSettingsActions(Action, Params, MakeShared<FJsonObject>());
        return Reply.IsValid() && Reply->GetBoolField(TEXT("success"));
    };
    const TSharedPtr<FJsonObject> Made = McpEditKeepsTestCases::Json(
        TEXT(R"({"name": "A_Clip", "skeletonPath": "/Engine/EngineMeshes/SkeletalCube_Skeleton", "numFrames": 5, "save": false})"));
    Made->SetStringField(TEXT("path"), Folder);
    HandleSequenceAssetActions(TEXT("create_animation_sequence"), Made, MakeShared<FJsonObject>());
    UAnimSequence* Clip = LoadAnimSequenceFromPath(Folder / TEXT("A_Clip"));
    if (!TestNotNull(TEXT("a clip to edit"), Clip))
    {
        return false;
    }

    const TCHAR* Root = TEXT("set_root_motion_settings");
    TestTrue(TEXT("the root lock alone is taken"), Ask(Root, TEXT(R"({"forceRootLock": true})")));
    TestTrue(TEXT("and leaves root motion off"), Clip->bForceRootLock && !Clip->bEnableRootMotion);
    TestTrue(TEXT("a lock pose is taken"), Ask(Root, TEXT(R"({"rootMotionRootLock": "zero"})")));
    TestTrue(TEXT("beside the lock"), Clip->bForceRootLock && Clip->RootMotionRootLock == ERootMotionRootLock::Zero);
    TestFalse(TEXT("a pose the engine does not know is refused"), Ask(Root, TEXT(R"({"rootMotionRootLock": "LastFrame"})")));
    TestFalse(TEXT("and so is a call with nothing to set"), Ask(Root, TEXT("{}")));
    TestTrue(TEXT("neither changed the pose"), Clip->RootMotionRootLock == ERootMotionRootLock::Zero);

    const TCHAR* Additive = TEXT("set_additive_settings");
    TestTrue(TEXT("the clip is made additive"), Ask(Additive, TEXT(R"({"additiveAnimType": "MeshSpaceAdditive"})")));
    TestTrue(TEXT("a base frame alone is taken"), Ask(Additive, TEXT(R"({"basePoseFrame": 2})")));
    TestTrue(TEXT("and it stays additive"), Clip->AdditiveAnimType == AAT_RotationOffsetMeshSpace && Clip->RefFrameIndex == 2);
    TestFalse(TEXT("nothing to set is refused"), Ask(Additive, TEXT("{}")));
    const TSharedPtr<FJsonObject> NoBase = McpEditKeepsTestCases::Json(TEXT(R"({"basePoseType": "AnimFrame", "save": false})"));
    NoBase->SetStringField(TEXT("assetPath"), Folder / TEXT("A_Clip"));
    const TSharedPtr<FJsonObject> Told = HandleSequenceSettingsActions(Additive, NoBase, MakeShared<FJsonObject>());
    TestTrue(TEXT("a base pose that names no animation is said to leave the clip a full pose"), Told.IsValid() && Told->HasField(TEXT("warnings")));
    // The engine drops a base of another skeleton whatever the pose type: the reply blamed the type, which was right.
    UAnimSequence* Other = NewObject<UAnimSequence>(CreatePackage(*(Folder / TEXT("A_Other"))), TEXT("A_Other"), RF_Public | RF_Standalone);
    Other->SetSkeleton(NewObject<USkeleton>(Other->GetOutermost(), TEXT("SK_Other")));
    NoBase->SetStringField(TEXT("basePoseAnimation"), Folder / TEXT("A_Other"));
    const TSharedPtr<FJsonObject> Foreign = HandleSequenceSettingsActions(Additive, NoBase, MakeShared<FJsonObject>());
    FString Warned;
    const TArray<TSharedPtr<FJsonValue>>* Warnings = nullptr;
    if (Foreign.IsValid() && Foreign->TryGetArrayField(TEXT("warnings"), Warnings))
    {
        for (const TSharedPtr<FJsonValue>& Each : *Warnings) Warned += Each->AsString() + TEXT("\n");
    }
    TestTrue(FString::Printf(TEXT("a base clip of another skeleton is told as that, and that the clip plays as a full pose:\n%s"), *Warned),
             Warned.Contains(TEXT("another skeleton")) && Warned.Contains(TEXT("full pose")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHitboxKeepsValuesTest, "EngineWire.Property.EditKeeps.Hitbox",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpHitboxKeepsValuesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    // Under /Game: the action answers success only once the Blueprint is saved, and nothing under /Temp ever is.
    const FString Folder = McpEditKeepsTestCases::NewFolder(TEXT("/Game"));
    ON_SCOPE_EXIT { McpEditKeepsTestCases::Discard(Folder, {TEXT("BP_Target")}); };
    FString Error;
    if (!TestNotNull(TEXT("a Blueprint to edit"), McpCombatHandlers::CreateActorBlueprint(AActor::StaticClass(), Folder, TEXT("BP_Target"), Error)))
    {
        return false;
    }
    const auto Ask = [this, &Folder](const TCHAR* Action, const TCHAR* Values, double Multiplier)
    {
        const FString Id = TEXT("edit-keeps-hitbox");
        const McpCombatHandlers::FCombatActionContext Context{*GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, Id,
            McpEditKeepsTestCases::Json(Values), nullptr, Action, FString(), Folder, Folder / TEXT("BP_Target")};
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&Context] { Context.HandleDamageExecution(); }, false);
        TestTrue(FString::Printf(TEXT("%s %s is taken (%s)"), Action, Values, *Reply.Message), Reply.bSuccess);
        TestEqual(TEXT("the multiplier the Blueprint now has"),
                  Reply.Result.IsValid() ? Reply.Result->GetNumberField(TEXT("damageMultiplier")) : -1.0, Multiplier);
        return Reply.Result;
    };
    const TCHAR* Setup = TEXT("setup_hitbox_component");
    Ask(TEXT("configure_hit_detection"), TEXT(R"({"hitboxType": "Box"})"), 1.0);
    Ask(Setup, TEXT(R"({"hitboxType": "Box", "damageMultiplier": 2.5, "isDamageZoneHead": true})"), 2.5);
    const TSharedPtr<FJsonObject> Resized = Ask(Setup, TEXT(R"({"hitboxType": "Box", "hitboxSize": {"extent": {"x": 5, "y": 6, "z": 7}}})"), 2.5);
    TestTrue(TEXT("a hitbox that is only resized stays a head zone"), Resized.IsValid() && Resized->GetBoolField(TEXT("isDamageZoneHead")));
    const TSharedPtr<FJsonObject> Untyped = Ask(Setup, TEXT(R"({"damageMultiplier": 4})"), 4.0);
    TestTrue(TEXT("with no type sent it is the box that is there"), Untyped.IsValid() && Untyped->GetStringField(TEXT("hitboxType")) == TEXT("Box"));
    const TSharedPtr<FJsonObject> Detected = Ask(TEXT("configure_hit_detection"), TEXT(R"({"damageMultiplier": 3})"), 3.0);
    TestTrue(TEXT("for hit detection as well"), Detected.IsValid() && Detected->GetStringField(TEXT("hitboxType")) == TEXT("Box"));
    Ask(TEXT("configure_hit_detection"), TEXT(R"({"hitboxType": "Sphere"})"), 3.0);
    return true;
}
#endif
