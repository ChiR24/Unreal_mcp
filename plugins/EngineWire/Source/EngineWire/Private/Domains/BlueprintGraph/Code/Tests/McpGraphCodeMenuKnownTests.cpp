#include "Domains/BlueprintGraph/Code/McpGraphCode.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeMenuKnownTest, "EngineWire.BlueprintGraph.Code.MenuKnown",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A look through the node menu passes over the entries it knows to have another title. What it knows hides nothing: a function
// that gets a title no entry had is found by it, and by the old one no more, and a second look finds what the first did.
bool FMcpGraphCodeMenuKnownTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeMenu_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_MenuKnown"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;
    if (!TestNotNull(TEXT("an Actor Blueprint with an event graph"), Events))
    {
        Package->MarkAsGarbage();
        return false;
    }
    const auto Offered = [&](const TCHAR* Name)
    {
        const TSet<FString> Title = {MenuTitleKey(Name)};
        return MenuEntries(Blueprint, Events, MenuCandidates(Title), Title).Num();
    };
    const auto Compiled = [Blueprint]
    {
        FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
        McpSafeCompileBlueprint(Blueprint);
        FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    };
    UEdGraph* Function = FBlueprintEditorUtils::CreateNewGraph(Blueprint, TEXT("McpOldTitle"), UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
    FBlueprintEditorUtils::AddFunctionGraph<UClass>(Blueprint, Function, true, nullptr);
    Compiled();
    TestTrue(TEXT("the function is on the menu"), Offered(TEXT("McpOldTitle")) > 0);
    TestEqual(TEXT("and nothing under a title nobody has"), Offered(TEXT("McpNewTitle")), 0);
    FBlueprintEditorUtils::RenameGraph(Function, TEXT("McpNewTitle"));
    Compiled();
    TestTrue(TEXT("renamed, it is found by its new title"), Offered(TEXT("McpNewTitle")) > 0);
    TestEqual(TEXT("and by the old one no more"), Offered(TEXT("McpOldTitle")), 0);

    // A read of one entry reads the graph that holds it, and all of them for a name none has, whose entries the refusal names.
    const TArray<UEdGraph*> All = ReadGraphs(Blueprint);
    TestTrue(TEXT("one function is read alone, in any case"), GraphsHolding(All, TEXT("mcpnewtitle")) == TArray<UEdGraph*>{Function});
    TestTrue(TEXT("one event with its graph alone"), All.Num() > 1 && GraphsHolding(All, TEXT("EventBeginPlay")) == TArray<UEdGraph*>{Events});
    TestTrue(TEXT("a name nobody has with all of them"), GraphsHolding(All, TEXT("McpNobody")) == All);

    const TSet<FString> Common = {MenuTitleKey(TEXT("PrintString")), MenuTitleKey(TEXT("GetActorLocation")), MenuTitleKey(TEXT("Delay"))};
    const TArray<FMenuEntry> First = MenuCandidates(Common);
    const double From = FPlatformTime::Seconds();
    const TArray<FMenuEntry> Second = MenuCandidates(Common);
    const double Looked = FPlatformTime::Seconds();
    MenuEntries(Blueprint, Events, Second, Common);
    AddInfo(FString::Printf(TEXT("a look through the menu took %.1f ms, judging the %d entries it found for one graph %.1f ms"), (Looked - From) * 1000.0,
                            Second.Num(), (FPlatformTime::Seconds() - Looked) * 1000.0));
    bool bSame = First.Num() >= Common.Num() && First.Num() == Second.Num();
    for (int32 At = 0; bSame && At < First.Num(); ++At)
    {
        bSame = First[At].Spawner == Second[At].Spawner && First[At].Owner == Second[At].Owner;
    }
    TestTrue(FString::Printf(TEXT("a second look finds what the first did (%d, %d)"), First.Num(), Second.Num()), bSame);
    // A look for several graphs' titles brings along what one of them does not hold.
    const TSet<FString> One = {MenuTitleKey(TEXT("PrintString"))};
    const int32 Alone = MenuEntries(Blueprint, Events, MenuCandidates(One), One).Num();
    TestTrue(TEXT("a graph's own titles are offered, whatever else was looked for"), Alone > 0 && MenuEntries(Blueprint, Events, Second, One).Num() == Alone);

    FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
    McpLetGoBlueprint(Blueprint);
    Package->ClearDirtyFlag();
    Package->MarkAsGarbage();
    return true;
}
#endif
