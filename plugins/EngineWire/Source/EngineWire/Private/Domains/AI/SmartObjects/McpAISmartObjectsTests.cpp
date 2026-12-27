#include "Domains/AI/SmartObjects/McpAISmartObjectsFeature.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSmartObjectSlotsTest, "EngineWire.AI.SmartObjectSlots",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A slot a call adds gets what the editor gives a new one: an ID of its own, by which the running game tells slots apart. Which
// slot is new is told to the engine in one way up to UE 5.7 and in another after it.
bool FMcpSmartObjectSlotsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    if (!McpAIHandlers::FindSmartObjectClass(TEXT("SmartObjectDefinition")))
    {
        AddInfo(TEXT("The SmartObjects plugin is off here."));
        return true;
    }
    const FString Name = TEXT("SO_Slots_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
    const FString Path = TEXT("/Game/_McpScratch/") + Name;
    const auto Ask = [&](const TCHAR* Action, double X)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), Action);
        Payload->SetStringField(TEXT("subAction"), Action);
        Payload->SetStringField(TEXT("name"), Name);
        Payload->SetStringField(TEXT("path"), TEXT("/Game/_McpScratch"));
        Payload->SetStringField(TEXT("definitionPath"), Path);
        const TSharedRef<FJsonObject> Offset = MakeShared<FJsonObject>();
        Offset->SetNumberField(TEXT("x"), X);
        Payload->SetObjectField(TEXT("offset"), Offset);
        const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("smart-object-slots"), [&]
            { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(TEXT("smart-object-slots"), TEXT("manage_ai"), Payload, nullptr); }, false);
        TestTrue(FString::Printf(TEXT("%s (%s)"), Action, *Reply.Message), Reply.bSuccess);
    };
    Ask(TEXT("create_smart_object_definition"), 0.0);
    Ask(TEXT("add_smart_object_slot"), 100.0);
    Ask(TEXT("add_smart_object_slot"), -100.0);

    const UObject* Definition = LoadObject<UObject>(nullptr, *(Path + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
    FStructProperty* Slot = nullptr;
    const FArrayProperty* Slots = McpAIHandlers::FindSmartObjectSlots(Definition, Slot);
    const FStructProperty* Id = Slots ? CastField<FStructProperty>(Slot->Struct->FindPropertyByName(TEXT("ID"))) : nullptr;
    TSet<FGuid> Ids;
    if (Id)
    {
        FScriptArrayHelper Each(Slots, Slots->ContainerPtrToValuePtr<void>(Definition));
        TestEqual(TEXT("two slots"), Each.Num(), 2);
        for (int32 Index = 0; Index < Each.Num(); ++Index)
        {
            Ids.Add(*Id->ContainerPtrToValuePtr<FGuid>(Each.GetRawPtr(Index)));
        }
        TestTrue(TEXT("each with an ID of its own"), Ids.Num() == 2 && !Ids.Contains(FGuid()));
    }
    McpSafeOperations::McpDeleteAssetAndFile(Path + TEXT(".") + Name);
    return true;
}
#endif
