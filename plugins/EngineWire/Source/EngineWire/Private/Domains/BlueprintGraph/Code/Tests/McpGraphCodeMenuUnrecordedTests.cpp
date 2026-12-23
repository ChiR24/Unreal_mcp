#include "Domains/BlueprintGraph/Code/McpGraphCode.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeMenuUnrecordedTest, "EngineWire.BlueprintGraph.Code.MenuUnrecorded",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What the engine makes for itself when its node menu is asked is in no undo step. The first question of a session makes a
// template Blueprint (PROTO_BP); in the step of a code write, undoing that step (a refused write takes itself back) marked it
// as garbage, and the editor died a little later in GetAuthoritativeClass. Only the first question of an editor can show it:
// run alone in a fresh one, this fails without FMenuRead.
bool FMcpGraphCodeMenuUnrecordedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeMenu_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Menu"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    const TSet<FString> Titles = {MenuTitleKey(TEXT("PrintString")), MenuTitleKey(TEXT("AddCustomEvent")), MenuTitleKey(TEXT("Branch"))};
    const auto Offered = [&]() { return MenuEntries(Blueprint, Events, MenuCandidates(Titles), Titles).Num(); };

    TArray<UObject*> Recorded;
    int32 First = 0;
    {
        const FScopedTransaction Step(FText::FromString(TEXT("McpGraphCodeMenuUnrecorded")));
        Blueprint->Modify();
        Blueprint->BlueprintDescription = TEXT("changed in the step"); // the engine keeps no step that changed nothing
        First = Offered();
        if (GUndo)
        {
            static_cast<FTransaction*>(GUndo)->GetTransactionObjects(Recorded);
        }
    }
    TestTrue(TEXT("the menu offers them"), First > 0);
    TestTrue(TEXT("the step records the Blueprint"), Recorded.Contains(Blueprint));
    for (const UObject* Object : Recorded)
    {
        TestFalse(FString::Printf(TEXT("%s is not the engine's own"), *GetPathNameSafe(Object)), Object && Object->GetOutermost() == GetTransientPackage());
    }
    TestTrue(TEXT("the step is undone"), GEditor && GEditor->UndoTransaction(false) && Blueprint->BlueprintDescription.IsEmpty());
    TestEqual(TEXT("and the menu still offers as many"), Offered(), First);

    McpLetGoBlueprint(Blueprint);
    Package->MarkAsGarbage();
    return true;
}
#endif
