// Copyright (c) 2025 EngineWire Contributors
//
// Known answers for the frame count (McpWriteTouches.cpp): a folder the request names names the assets inside it, a
// sibling folder that only shares its name's start does not, an actor's row is in its level's package, and a row
// nothing names is counted; and for the older rule's counts when mined (McpWriteMineLoad.cpp DropCensored).

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"
#include "Domains/Debug/WriteContracts/Mining/McpWriteMineParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Journal/McpChangeJournal.h"
#include "Misc/AutomationTest.h"

namespace
{
using namespace McpWriteContracts;

int32 UnnamedAfter(const TArray<FString>& Paths, const FString& Sent)
{
    TArray<McpChangeJournal::FRequestTouch> Touches;
    for (const FString& Path : Paths)
    {
        McpChangeJournal::FRequestTouch& Touch = Touches.AddDefaulted_GetRef();
        Touch.Path = Path;
        Touch.bDeleted = true;
    }
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("path"), Sent);
    FScopeRead Root;
    AddTouchCounts(Touches, Payload, MakeShared<FJsonObject>(), Root);
    const TSharedPtr<FJsonValue>* Unnamed = Root.Vars.Find(TEXT("@frame/unnamed#"));
    return Unnamed ? static_cast<int32>((*Unnamed)->AsNumber()) : -1;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWriteFrameTest, "EngineWire.Debug.WriteContracts.Frame",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpWriteFrameTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const TArray<FString> Inside = {TEXT("/Game/Kit/Chain0/M_Base0.M_Base0"), TEXT("/Game/Kit/Chain0/Sub/MI_Child0"),
                                    TEXT("/Game/Kit/Chain0/L_Map.L_Map:PersistentLevel.Light_1")};
    TestEqual(TEXT("a named folder names what is in it, however deep"), UnnamedAfter(Inside, TEXT("/Game/Kit/Chain0")), 0);
    TestEqual(TEXT("the folder sent with a trailing slash names it too"), UnnamedAfter(Inside, TEXT("/Game/Kit/Chain0/")), 0);
    TestEqual(TEXT("a sibling sharing the name's start is not inside it"), UnnamedAfter({TEXT("/Game/Kit/Chain01/M_X")}, TEXT("/Game/Kit/Chain0")), 1);
    TestEqual(TEXT("an asset path names no other asset"), UnnamedAfter({TEXT("/Game/Kit/Chain0/MI_Child0")}, TEXT("/Game/Kit/Chain0/MI_Parent0")), 1);
    TestEqual(TEXT("an actor of a level is in the level's package"),
              UnnamedAfter({TEXT("/Game/Maps/L_Hub.L_Hub:PersistentLevel.Light_1")}, TEXT("/Game/Maps/L_Hub")), 0);
    TestEqual(TEXT("even where the world is named apart from its package"),
              UnnamedAfter({TEXT("/Temp/Untitled_2.Untitled:PersistentLevel.WorldSettings")}, TEXT("/Temp/Untitled_2")), 0);
    TestEqual(TEXT("and not in another level's"), UnnamedAfter({TEXT("/Temp/Untitled_2.Untitled:PersistentLevel.WorldSettings")}, TEXT("/Temp/Untitled_1")), 1);

    // An older rule's zeros are kept only where none of its counts was set aside: the rest are selected by outcome.
    TMap<FString, Mining::FScopes> ByCapability;
    const auto Add = [&ByCapability](const TCHAR* Capability, bool bOlder, bool bSetAside) {
        FStoredSample& Sample = ByCapability.FindOrAdd(Capability).FindOrAdd(FString()).AddDefaulted_GetRef();
        Sample.FrameRead = bOlder ? FrameRule - 1 : FrameRule;
        if (bSetAside) Sample.SetAside.Add(TEXT("@frame/unnamed#"), FrameRule);
        else Sample.Vars.Add(TEXT("@frame/unnamed#"), MakeShared<FJsonValueNumber>(0));
    };
    Add(TEXT("asset.delete"), true, true);
    Add(TEXT("asset.delete"), true, false);
    Add(TEXT("asset.delete"), false, false);
    Add(TEXT("asset.rename"), true, false);
    Mining::DropCensored(ByCapability);
    const TArray<FStoredSample>& Deletes = ByCapability[TEXT("asset.delete")][FString()];
    TestTrue(TEXT("a censored capability's older zero is set aside"), !Deletes[1].Vars.Contains(TEXT("@frame/unnamed#")));
    TestTrue(TEXT("its current-rule count stays"), Deletes[2].Vars.Contains(TEXT("@frame/unnamed#")));
    TestTrue(TEXT("an uncensored capability keeps its older zeros"), ByCapability[TEXT("asset.rename")][FString()][0].Vars.Contains(TEXT("@frame/unnamed#")));

    // A reading is set aside only from the lines read before the rule whose change set it aside: a later rule's change
    // (BindRule 3) does not take from its predecessor's lines what an earlier one's change (2) set aside.
    const TCHAR* Exists = TEXT("@in.tree.name/@exists");
    TArray<FStoredSample>& Widgets = ByCapability.FindOrAdd(TEXT("blueprint.add_panel_widget")).FindOrAdd(FString());
    const auto AddBound = [&Widgets, Exists](int32 Bind, bool bSetAside) {
        FStoredSample& Sample = Widgets.AddDefaulted_GetRef();
        Sample.BindRead = Bind;
        if (bSetAside) Sample.SetAside.Add(Exists, 2);
        else Sample.Vars.Add(Exists, MakeShared<FJsonValueBoolean>(true));
    };
    AddBound(0, true);
    AddBound(0, false);
    AddBound(2, false);
    AddBound(BindRule, false);
    Mining::DropCensored(ByCapability);
    TestFalse(TEXT("a line before rule 2 loses what rule 2's change set aside"), Widgets[1].Vars.Contains(Exists));
    TestTrue(TEXT("a rule 2 line keeps it under a later rule"), Widgets[2].Vars.Contains(Exists));
    TestTrue(TEXT("and so does a current line"), Widgets[3].Vars.Contains(Exists));
    return true;
}
#endif
