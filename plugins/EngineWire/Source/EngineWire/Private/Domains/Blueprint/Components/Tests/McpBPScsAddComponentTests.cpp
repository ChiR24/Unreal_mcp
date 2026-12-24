// McpBPScsAddComponentTests.cpp — a component added with its place and its properties in one call is compiled once, for all of
// them, and has them all; one property that does not fit leaves the component there, compiled, and is named.

#include "Core/Requests/McpResponseCaptureRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Editor.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPScsAddComponentTest, "EngineWire.Blueprint.Components.AddCompilesOnce",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpBPScsAddComponentTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Path = TEXT("/Temp/McpScsAdd_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_Add");
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*Path), TEXT("BP_Add"), BPTYPE_Normal,
                                                                   UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    McpSafeCompileBlueprint(Blueprint);
    int32 Compiles = 0;
    Blueprint->OnCompiled().AddLambda([&Compiles](UBlueprint*) { ++Compiles; });
    const auto Add = [&](const TCHAR* Fields)
    {
        const FString Id = TEXT("scs-add-test");
        TSharedPtr<FJsonObject> Payload;
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
            TEXT(R"({"action": "add_scs_component", "blueprintPath": "%s", "save": false, "componentClass": "PointLightComponent", %s})"), *Path, Fields)), Payload);
        Compiles = 0;
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
        }, false);
    };
    const auto LightOf = [Blueprint](const TCHAR* Name)
    {
        const USCS_Node* Node = Blueprint->SimpleConstructionScript->FindSCSNode(Name);
        return Node && Blueprint->GeneratedClass->FindPropertyByName(Name) ? Cast<UPointLightComponent>(Node->ComponentTemplate) : nullptr;
    };

    const FMcpCapturedResponse Added = Add(TEXT(R"("componentName": "Lamp", "location": {"x": 10, "y": 20, "z": 30}, "scale": {"x": 2, "y": 2, "z": 2},
        "properties": {"Intensity": 123, "AttenuationRadius": 321, "bVisible": false})"));
    TestTrue(FString::Printf(TEXT("a component is added with a place and three properties (%s)"), *Added.Message), Added.bSuccess);
    TestEqual(TEXT("compiled once for all of them"), Compiles, 1);
    TestTrue(TEXT("as the reply says"), Added.Result.IsValid() && GetJsonBoolField(Added.Result, TEXT("compiled")) && !GetJsonBoolField(Added.Result, TEXT("saved")));
    const UPointLightComponent* Lamp = LightOf(TEXT("Lamp"));
    TestTrue(TEXT("it stands where it was put, on the class"), Lamp && Lamp->GetRelativeLocation() == FVector(10, 20, 30) && Lamp->GetRelativeScale3D() == FVector(2, 2, 2));
    TestTrue(TEXT("with what it was given"), Lamp && Lamp->Intensity == 123.0f && Lamp->AttenuationRadius == 321.0f && !Lamp->GetVisibleFlag());

    const FMcpCapturedResponse Wrong = Add(TEXT(R"("componentName": "Spark", "properties": {"Intensity": 5, "NoSuchThing": 1})"));
    TestTrue(FString::Printf(TEXT("a property it has not got is named (%s)"), *Wrong.Message), !Wrong.bSuccess && Wrong.ErrorCode == TEXT("SCS_PROPERTY_FAILED") && Wrong.Message.Contains(TEXT("NoSuchThing (")));
    const UPointLightComponent* Spark = LightOf(TEXT("Spark"));
    TestTrue(TEXT("the component is there all the same, compiled, with the other"), Spark && Spark->Intensity == 5.0f && Blueprint->Status == BS_UpToDate);

    const FMcpCapturedResponse Plain = Add(TEXT(R"("componentName": "Bare")"));
    TestTrue(FString::Printf(TEXT("one with nothing to set is compiled once too (%d)"), Compiles), Plain.bSuccess && Compiles == 1 && LightOf(TEXT("Bare")));

    McpLetGoBlueprint(Blueprint);
    Blueprint->GetPackage()->MarkAsGarbage();
    return true;
}
#endif
