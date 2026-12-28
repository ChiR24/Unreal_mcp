// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/Placement/McpPartPlacement.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/BoxComponent.h"
#include "Components/PostProcessComponent.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPartTellTest, "EngineWire.ControlActor.PartsInsideEachOther", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
#if MCP_HAS_POSTPROCESS_ASKS_BODY
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPartLookTest, "EngineWire.ControlActor.LookWithoutBody", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A post process in a box nothing can touch shows in the editor's viewport alone, and that is said; one in a box that can be asked, and one
// for the whole world, are left alone.
bool FMcpPartLookTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* const World = McpHandlerUtils::GetEditorWorld();
    AActor* const Room = World ? World->SpawnActor<AActor>() : nullptr;
    if (!TestNotNull(TEXT("a room"), Room)) return false;
    UBoxComponent* const Zone = NewObject<UBoxComponent>(Room, TEXT("Zone"));
    Room->SetRootComponent(Zone);
    UPostProcessComponent* const Look = NewObject<UPostProcessComponent>(Room, TEXT("Look"));
    Look->SetupAttachment(Zone);
    const auto Notes = [&](ECollisionEnabled::Type Asked, bool bUnbound, const TSet<FString>& Focus)
    {
        Zone->SetCollisionEnabled(Asked);
        Look->bUnbound = bUnbound;
        TArray<FString> Told;
        McpPartPlacement::NoteParts(Room, Focus, Told);
        return FString::Join(Told, TEXT(" "));
    };
    const FString Told = Notes(ECollisionEnabled::NoCollision, false, {TEXT("Zone")});
    TestTrue(TEXT("told, naming both, when the box alone was edited: ") + Told, Told.Contains(TEXT("'Look'")) && Told.Contains(TEXT("'Zone'")) && Told.Contains(TEXT("QueryOnly")));
    TestTrue(TEXT("not where another part was"), Notes(ECollisionEnabled::NoCollision, false, {TEXT("Lamp")}).IsEmpty());
    TestTrue(TEXT("nor in a box that can be asked"), Notes(ECollisionEnabled::QueryOnly, false, {}).IsEmpty());
    TestTrue(TEXT("nor for the whole world"), Notes(ECollisionEnabled::NoCollision, true, {}).IsEmpty());
    World->EditorDestroyActor(Room, false);
    return true;
}
#endif

// A wheel two centimetres into its arch is how a car is built. A rider's legs through the mount, and a plate wholly inside the hull, are not.
bool FMcpPartTellTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpPartPlacement::FPartAudit Audit;
    const auto Add = [&Audit](const TCHAR* Part, const TCHAR* Other, double Depth, double Share, double Size)
    {
        McpPartPlacement::FPartIssue& Issue = Audit.Issues.AddDefaulted_GetRef();
        Issue.Component = Part;
        Issue.Other = Other;
        Issue.Kind = *Other ? TEXT("buried") : TEXT("sunk");
        Issue.Depth = Depth;
        Issue.InsideShare = Share;
        Issue.Size = Size;
        Issue.Issue = FString::Printf(TEXT("%s by itself."), Part);
    };
    Add(TEXT("Leg"), TEXT("Mount"), 12.0, 0.15, 12.0);
    Add(TEXT("Foot"), TEXT(""), 8.0, 0.0, 0.0);
    Add(TEXT("Wheel"), TEXT("Body"), 2.0, 0.02, 76.0);
    Add(TEXT("Plate"), TEXT("Hull"), 2.0, 1.0, 100.0);
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FString> Said;
    TestEqual(TEXT("three are told"), McpPartPlacement::TellParts(Audit, Rows, Said), 3);
    TestEqual(TEXT("a row for each"), Rows.Num(), 3);
    TestEqual(TEXT("one sentence for those inside another, and the sunk one's own"), Said.Num(), 2);
    TestTrue(TEXT("it names both and no wheel: ") + Said.Last(), Said.Last().Contains(TEXT("'Leg' 12.0 units into 'Mount' (15% of its surface), 'Plate' 2.0 units into 'Hull' (100%")) && !Said.Last().Contains(TEXT("Wheel")));
    return true;
}
#endif
