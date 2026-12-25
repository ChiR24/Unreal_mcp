// McpPropSetBatchTests.cpp — several values written by one call are one undo step, and one of them that is refused half-way
// (a struct stops at the member it cannot take, the ones before it written) leaves nothing of itself, sent alone, beside
// values that are taken, or as a Blueprint's default.

#include "Testing/McpIsolatedTest.h"
#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EdGraphSchema_K2.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropSetBatchTest, "EngineWire.Property.SetBatch",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPropRefusedDefaultTest, "EngineWire.Property.RefusedDefault",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPropSetBatchTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    AddExpectedError(TEXT("Unable (to )?import"), EAutomationExpectedErrorFlags::Contains, 0); // the engine's converter logs what it refuses
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    UEngineWireSubsystem* Subsystem = GEditor && GEditor->Trans ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    const bool bWasDirty = World && World->GetOutermost()->IsDirty();
    APostProcessVolume* Volume = World && Subsystem ? World->SpawnActor<APostProcessVolume>() : nullptr;
    if (!TestNotNull(TEXT("a volume in the editor's level"), Volume))
    {
        return false;
    }
    const float Warmth = Volume->Settings.WhiteTemp, Weight = Volume->BlendWeight, Radius = Volume->BlendRadius, Priority = Volume->Priority;
    const auto Write = [Volume, Subsystem](const TCHAR* Json)
    {
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Payload);
        Payload->SetStringField(TEXT("action"), TEXT("set_property"));
        Payload->SetStringField(TEXT("objectPath"), Volume->GetPathName());
        const FString Id = TEXT("property-batch-test");
        return McpCaptureResponse(Id, [&] { Subsystem->RunHandlerInProcess(Id, TEXT("inspect"), Payload, nullptr); }, false);
    };
    const auto Steps = [] { return GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount(); };
    GEditor->ResetTransaction(FText::FromString(TEXT("property batch test")));

    const FMcpCapturedResponse Alone = Write(TEXT(R"({"propertyName": "Settings", "value": {"WhiteTemp": 3000, "AutoExposureMethod": "NoSuchMethod"}})"));
    TestFalse(FString::Printf(TEXT("a struct with a member it cannot take is refused (%s)"), *Alone.Message), Alone.bSuccess);
    TestEqual(TEXT("with nothing of it written"), Volume->Settings.WhiteTemp, Warmth);
    TestEqual(TEXT("and no undo step"), Steps(), 0);

    const FMcpCapturedResponse Beside = Write(TEXT(R"({"properties": {"BlendWeight": 0.5, "Settings": {"WhiteTemp": 3000, "AutoExposureMethod": "NoSuchMethod"}}})"));
    TestEqual(TEXT("beside a value that is taken, the reply names the one that is not"), Beside.ErrorCode, FString(TEXT("PROPERTY_BATCH_INCOMPLETE")));
    TestEqual(TEXT("nothing of it is written there either"), Volume->Settings.WhiteTemp, Warmth);
    TestEqual(TEXT("the other stands"), Volume->BlendWeight, 0.5f);
    TestEqual(TEXT("as one step"), Steps(), 1);
    GEditor->UndoTransaction();
    TestEqual(TEXT("which one undo takes back"), Volume->BlendWeight, Weight);

    const FMcpCapturedResponse Three = Write(TEXT(R"({"properties": {"BlendWeight": 0.25, "BlendRadius": 10, "Priority": 3}})"));
    TestTrue(FString::Printf(TEXT("three values are written (%s)"), *Three.Message), Three.bSuccess && Volume->BlendRadius == 10.0f && Volume->Priority == 3.0f);
    TestEqual(TEXT("as one step too"), Steps(), 1);
    GEditor->UndoTransaction();
    TestTrue(TEXT("and one undo takes all three back"), Volume->BlendWeight == Weight && Volume->BlendRadius == Radius && Volume->Priority == Priority);

    World->EditorDestroyActor(Volume, false);
    World->GetOutermost()->SetDirtyFlag(bWasDirty);
    GEditor->ResetTransaction(FText::FromString(TEXT("property batch test")));
    return true;
}

bool FMcpPropRefusedDefaultTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    AddExpectedError(TEXT("Unable (to )?import"), EAutomationExpectedErrorFlags::Contains, 0); // the engine's converter logs what it refuses
    const FString Path = TEXT("/Temp/McpRefusedDefault_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_Volume");
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(APostProcessVolume::StaticClass(), CreatePackage(*Path), TEXT("BP_Volume"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    FEdGraphPinType Look;
    Look.PinCategory = UEdGraphSchema_K2::PC_Struct;
    Look.PinSubCategoryObject = FPostProcessSettings::StaticStruct();
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Look"), Look);
    McpSafeCompileBlueprint(Blueprint);
    // One the native parent has, one the Blueprint declares: each goes through a writer of its own.
    for (const TCHAR* Name : {TEXT("Settings"), TEXT("Look")})
    {
        const auto Warmth = [Blueprint, Name]
        {
            const FStructProperty* Held = FindFProperty<FStructProperty>(Blueprint->GeneratedClass, Name);
            return Held ? Held->ContainerPtrToValuePtr<FPostProcessSettings>(Blueprint->GeneratedClass->GetDefaultObject())->WhiteTemp : 0.0f;
        };
        const float Before = Warmth();
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(TEXT(R"({"action": "set_default", "propertyValue": {"WhiteTemp": 3000, "AutoExposureMethod": "NoSuchMethod"}})"))), Payload);
        Payload->SetStringField(TEXT("blueprintPath"), Path);
        Payload->SetStringField(TEXT("propertyName"), Name);
        const FString Id = TEXT("refused-default-test");
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr); }, false);
        TestTrue(FString::Printf(TEXT("%s: a value it cannot take whole is refused (%s: %s)"), Name, *Reply.ErrorCode, *Reply.Message), Reply.ErrorCode == TEXT("CONVERSION_FAILED"));
        TestTrue(FString::Printf(TEXT("%s: and nothing of it is left in the default (%g, was %g)"), Name, Warmth(), Before), Before > 0.0f && Warmth() == Before);
    }
    McpLetGoBlueprint(Blueprint);
    Blueprint->GetPackage()->MarkAsGarbage();
    return true;
}
#endif
