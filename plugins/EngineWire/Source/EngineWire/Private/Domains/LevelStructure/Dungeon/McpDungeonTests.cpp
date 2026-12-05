// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LevelStructure/Dungeon/McpDungeon.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDungeonTest, "EngineWire.LevelStructure.Dungeon",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpDungeon::FSpec Small(int32 Keys, int32 Seed)
{
    McpDungeon::FSpec Spec;
    Spec.Keys = Keys;
    Spec.Seed = Seed;
    Spec.MinFloor = 40;
    Spec.MaxFloor = 80;
    Spec.MinDistance = 8;
    Spec.Treasures = 1;
    return Spec;
}

// A corridor x = 2..8 at y = 2: start, key, door, goal in a row, so the door is between the key and the goal.
McpDungeon::FLayout Corridor()
{
    McpDungeon::FLayout Layout;
    for (int32 X = 2; X <= 8; ++X) Layout.Floor.Add(FIntPoint(X, 2));
    Layout.Start = FIntPoint(2, 2);
    Layout.Keys = {FIntPoint(3, 2)};
    Layout.Doors = {FIntPoint(5, 2)};
    Layout.Goal = FIntPoint(8, 2);
    return Layout;
}
} // namespace

// Known answers. A spec of two keys and a treasure gives a layout the independent check passes, with every item on
// the floor and the rows drawing it; the same seed gives the same dungeon. A layout with its door before its key is
// caught by the check, and so is one whose goal is reached around the door. Counting conflicts are named before any
// search; a conflict only the search finds (every inner cell floor, yet no open 2x2 and doors in passages) is named
// and shrunk to the rules it needs.
bool FMcpDungeonTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const McpDungeon::FSpec Spec = Small(2, 3);
    const McpDungeon::FGenerated Made = McpDungeon::Generate(Spec);
    TestTrue(TEXT("a layout"), Made.Outcome == McpDungeon::EOutcome::Layout);
    TestEqual(TEXT("the independent check passes"), McpDungeon::Check(Made.Layout, Spec).Num(), 0);
    TestEqual(TEXT("two keys"), Made.Layout.Keys.Num(), 2);
    TestEqual(TEXT("one treasure"), Made.Layout.Treasures.Num(), 1);
    const TArray<FString> Rows = McpDungeon::Rows(Made.Layout, Spec);
    TestEqual(TEXT("a row per cell row"), Rows.Num(), Spec.Height);
    TestTrue(TEXT("the rows draw start, goal, keys and doors"), FString::Join(Rows, TEXT("")).Contains(TEXT("S")) &&
             FString::Join(Rows, TEXT("")).Contains(TEXT("G")) && FString::Join(Rows, TEXT("")).Contains(TEXT("b")) &&
             FString::Join(Rows, TEXT("")).Contains(TEXT("B")));
    const McpDungeon::FGenerated Again = McpDungeon::Generate(Spec);
    TestTrue(TEXT("the same seed, the same dungeon"), Again.Outcome == McpDungeon::EOutcome::Layout &&
             McpDungeon::Rows(Again.Layout, Spec) == Rows);

    McpDungeon::FSpec Line;
    Line.Width = 10;
    Line.Height = 3;
    Line.MinFloor = 1;
    Line.MaxFloor = 20;
    Line.MinDistance = 0;
    TestEqual(TEXT("a key before its door passes"), McpDungeon::Check(Corridor(), Line).Num(), 0);
    McpDungeon::FLayout Behind = Corridor();
    Behind.Keys = {FIntPoint(7, 2)};
    TestTrue(TEXT("a key behind its own door is unreachable"), McpDungeon::Check(Behind, Line).Contains(TEXT("key_1_unreachable")));
    McpDungeon::FLayout Around = Corridor();
    for (int32 X = 4; X <= 6; ++X) Around.Floor.Add(FIntPoint(X, 1));
    TestTrue(TEXT("a door the floor runs around is skippable"), McpDungeon::Check(Around, Line).Contains(TEXT("door_1_skippable")));

    McpDungeon::FSpec Counted = Small(1, 0);
    Counted.MinFloor = 90;
    Counted.MaxFloor = 50;
    const McpDungeon::FGenerated Lint = McpDungeon::Generate(Counted);
    TestTrue(TEXT("counting: minFloor over maxFloor"), Lint.Outcome == McpDungeon::EOutcome::Impossible &&
             Lint.Conflict.Contains(TEXT("floor_min")) && Lint.Conflict.Contains(TEXT("floor_max")) && !Lint.Why.IsEmpty());
    Counted.MinFloor = 120; // over the 100 cells inside: floor_min alone cannot hold
    Counted.Keys = 4;
    Counted.Treasures = 12;
    Counted.MaxFloor = 15; // and 22 items over 15 floor cells: a conflict of three rules, named in why
    const McpDungeon::FGenerated Over = McpDungeon::Generate(Counted);
    TestTrue(TEXT("counting: the smallest conflict, the others in why"), Over.bMinimal &&
             Over.Conflict == TArray<FString>{TEXT("floor_min")} && Over.Why.Contains(TEXT("also")));
    Counted.MinFloor = 0;
    Counted.MaxFloor = 9; // the 10 cells of the start, goal, keys and doors are over it even without treasures
    const McpDungeon::FGenerated Items = McpDungeon::Generate(Counted);
    TestTrue(TEXT("counting: treasure_count only when the treasures make the difference"), Items.Outcome == McpDungeon::EOutcome::Impossible &&
             !Items.Conflict.Contains(TEXT("treasure_count")) && Items.Conflict.Contains(TEXT("floor_max")));
    McpDungeon::FSpec Far = Small(1, 0);
    Far.MinFloor = 5;
    Far.MaxFloor = 14;
    Far.Treasures = 0;
    Far.MinDistance = 14; // a walk of 15 cells over 14: the search alone runs out of time proving it
    const McpDungeon::FGenerated Walk = McpDungeon::Generate(Far);
    TestTrue(TEXT("counting: a goal too far for the floor allowed"), Walk.Outcome == McpDungeon::EOutcome::Impossible &&
             Walk.Conflict == TArray<FString>{TEXT("goal_far"), TEXT("goal_reachable"), TEXT("floor_max")});

    McpDungeon::FSpec Full;
    Full.Width = 5;
    Full.Height = 5;
    Full.MinFloor = 9;
    Full.MaxFloor = 9;
    Full.MinDistance = 0;
    const McpDungeon::FGenerated Searched = McpDungeon::Generate(Full);
    TestTrue(TEXT("search: impossible"), Searched.Outcome == McpDungeon::EOutcome::Impossible);
    TestTrue(TEXT("search: the conflict needs floor_min"), Searched.Conflict.Contains(TEXT("floor_min")));
    TestTrue(TEXT("search: shrunk to the rules it needs"), Searched.bMinimal && Searched.Conflict.Num() <= 3 &&
             !Searched.Conflict.Contains(TEXT("treasure_count")) && !Searched.Conflict.Contains(TEXT("goal_far")));
    return true;
}
#endif
