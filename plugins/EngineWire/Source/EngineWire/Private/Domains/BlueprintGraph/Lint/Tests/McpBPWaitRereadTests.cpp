#include "Domains/BlueprintGraph/Code/Tests/McpGraphCodeTestKit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "EdGraphSchema_K2.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPDiag.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBPWaitRereadTest, "EngineWire.BlueprintGraph.Checks.WaitReread",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A value written on every run and read behind a Delay may be the next run's: told of a cast of a variable, and not of one of the
// game mode, which every run casts the same. What the last compile found as well is told once.
bool FMcpBPWaitRereadTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpWaitReread_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Wait"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    FEdGraphPinType Actor;
    Actor.PinCategory = UEdGraphSchema_K2::PC_Object;
    Actor.PinSubCategoryObject = AActor::StaticClass();
    FBlueprintEditorUtils::AddMemberVariable(Blueprint, TEXT("Target"), Actor);
    McpSafeCompileBlueprint(Blueprint);
    FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    TArray<FString> Taken;
    TestEqual(TEXT("two events with a cast, a wait and a read of it are written"), McpGraphCodeTestKit::WriteInto(Blueprint, Events, TEXT(R"(
(event Custom|Same
  (bind _mode (Utilities|Casting|CastToGameModeBase (Game|GetGameMode)))
  (Utilities|FlowControl|Delay 1.0)
  (if (Utilities|IsValid _mode)
    (Development|PrintString "same")))
(event Custom|Other
  (bind _pawn (Utilities|Casting|CastToPawn (Variables|Default|GetTarget)))
  (Utilities|FlowControl|Delay 1.0)
  (if (Utilities|IsValid _pawn)
    (Development|PrintString "other"))))"), Taken), FString());
    TArray<TSharedPtr<FJsonValue>> Found;
    McpAddWaitRereadWarnings(Blueprint, Found);
    const FString Said = Found.Num() > 0 ? Found[0]->AsObject()->GetStringField(TEXT("message")) : FString();
    TestTrue(FString::Printf(TEXT("the cast of the variable is told of, and it alone (%d: %s)"), Found.Num(), *Said), Found.Num() == 1 && Said.Contains(TEXT("Cast To Pawn")));

    TestEqual(TEXT("a finding is told"), McpNewFindings(Blueprint, {TEXT("a")}).Num(), 1);
    TestEqual(TEXT("not again at the next compile"), McpNewFindings(Blueprint, {TEXT("a")}).Num(), 0);
    TestEqual(TEXT("a new one beside it is"), FString::Join(McpNewFindings(Blueprint, {TEXT("a"), TEXT("b")}), TEXT(" ")), FString(TEXT("b")));
    McpNewFindings(Blueprint, {});
    TestEqual(TEXT("one that was gone and is back is told"), McpNewFindings(Blueprint, {TEXT("a")}).Num(), 1);
    McpNewFindings(Blueprint, {});

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
