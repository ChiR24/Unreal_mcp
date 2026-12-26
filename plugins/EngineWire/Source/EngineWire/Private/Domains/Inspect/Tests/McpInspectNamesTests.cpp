// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/McpInspectShared.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LightComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Security/McpSecretMask.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInspectNamesTest, "EngineWire.Inspect.NamesAsPromised",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What a contract names is found and answered by that name: runtime_report's component by the property that holds it as by
// its object name, inspect_object's actor under actorName, control_actor list's property keyed as it was asked for.
bool FMcpInspectNamesTest::RunTest(const FString &Parameters)
{
    (void)Parameters;
    UWorld *World = McpHandlerUtils::GetEditorWorld();
    UEngineWireSubsystem *Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    APointLight *Light = World && Subsystem ? World->SpawnActor<APointLight>() : nullptr;
    if (!TestNotNull(TEXT("a light in the editor's level"), Light))
    {
        return false;
    }
    const FString Label = TEXT("McpNames_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Light->SetActorLabel(Label);

    const auto Described = [Light](const FString &Name)
    {
        return McpInspectHandlers::McpDescribeRuntimeActor(Light, {Name}, {}, nullptr)->GetArrayField(TEXT("components")).Num();
    };
    TestEqual(TEXT("runtime_report finds the light component by its object name"), Described(Light->GetLightComponent()->GetName()), 1);
    TestEqual(TEXT("and by the property that holds it"), Described(TEXT("PointLightComponent")), 1);
    TestEqual(TEXT("a name it does not go by finds none"), Described(TEXT("NoSuchComponent")), 0);

    const auto Ask = [Subsystem](const TCHAR *Tool, const TSharedRef<FJsonObject> &Payload)
    {
        const FString Id = TEXT("inspect-names-test");
        return McpCaptureResponse(Id, [&] { Subsystem->RunHandlerInProcess(Id, Tool, Payload, nullptr); }, false);
    };
    const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
    Object->SetStringField(TEXT("action"), TEXT("inspect_object"));
    Object->SetStringField(TEXT("objectPath"), Light->GetPathName());
    const FMcpCapturedResponse Inspected = Ask(TEXT("inspect"), Object);
    FString Named;
    TestTrue(FString::Printf(TEXT("inspect_object answers (%s)"), *Inspected.Message),
             Inspected.bSuccess && Inspected.Result.IsValid() && Inspected.Result->TryGetStringField(TEXT("actorName"), Named));
    TestEqual(TEXT("with the actor's label as actorName"), Named, Label);

    const TSharedRef<FJsonObject> List = MakeShared<FJsonObject>();
    List->SetStringField(TEXT("action"), TEXT("list"));
    List->SetStringField(TEXT("filter"), Label);
    List->SetArrayField(TEXT("propertyNames"), McpHandlerUtils::ToJsonStringArray({FString(TEXT("bhidden"))}));
    const FMcpCapturedResponse Listed = Ask(TEXT("control_actor"), List);
    const TArray<TSharedPtr<FJsonValue>> *Rows = nullptr;
    const TSharedPtr<FJsonObject> *Values = nullptr;
    FString Key;
    if (TestTrue(FString::Printf(TEXT("list answers with the light's row (%s)"), *Listed.Message),
                 Listed.Result.IsValid() && Listed.Result->TryGetArrayField(TEXT("actors"), Rows) && Rows->Num() == 1 &&
                     (*Rows)[0]->AsObject()->TryGetObjectField(TEXT("properties"), Values)))
    {
        // Read off the pairs: a JSON object finds a field in any case.
        for (const auto &Pair : (*Values)->Values)
        {
            Key = McpJsonKey(Pair.Key);
        }
        TestTrue(FString::Printf(TEXT("a property is keyed as it was asked for (%s)"), *Key), Key.Equals(TEXT("bhidden"), ESearchCase::CaseSensitive));
    }

    const TSharedRef<FJsonObject> Several = MakeShared<FJsonObject>();
    Several->SetStringField(TEXT("action"), TEXT("get_property"));
    Several->SetStringField(TEXT("actorName"), Label);
    Several->SetArrayField(TEXT("propertyNames"), McpHandlerUtils::ToJsonStringArray({FString(TEXT("NoSuchSetting"))}));
    const FMcpCapturedResponse None = Ask(TEXT("inspect"), Several);
    TestTrue(FString::Printf(TEXT("names of which none is there are refused by name (%s)"), *None.Message), !None.bSuccess && None.Message.Contains(TEXT("NoSuchSetting")));
    World->EditorDestroyActor(Light, false);

    // A member of a kind with no value of its own (a field path) stood empty in the reply, and writing that closed the editor.
    const TSharedRef<FJsonObject> Struct = MakeShared<FJsonObject>();
    Struct->SetStringField(TEXT("action"), TEXT("inspect_struct"));
    Struct->SetStringField(TEXT("structPath"), TEXT("/Script/GameplayAbilities.GameplayAttribute"));
    const TSharedPtr<FJsonObject> Told = Ask(TEXT("inspect"), Struct).Result;
    if (TestTrue(TEXT("inspect_struct answers"), Told.IsValid()))
    {
        Told->SetField(TEXT("empty"), nullptr);
        Told->SetField(TEXT("hollow"), MakeShared<FJsonValueObject>(TSharedPtr<FJsonObject>()));
        Told->SetNumberField(TEXT("endless"), std::numeric_limits<double>::infinity());
        McpMaskSecretsDeep(Told);
        FString Text;
        FJsonSerializer::Serialize(Told.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
        TestTrue(FString::Printf(TEXT("with every member, and what is missing is null (%s)"), *Text), Text.Contains(TEXT("AttributeOwner")) && Text.Contains(TEXT("\"empty\": null")) && Text.Contains(TEXT("\"hollow\": null")) && Text.Contains(TEXT("\"endless\": null")));
    }
    return true;
}
#endif
