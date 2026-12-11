// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Interiors/McpInteriorBrief.h"
#include "Domains/Environment/Interiors/McpInteriorModelPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInteriorTest, "EngineWire.Environment.Interior",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpInterior::FPiece Piece(const TCHAR* Name, FVector2D Center, FVector2D Half, double YawDeg, double Bottom, double Top)
{
    McpInterior::FPiece Out;
    Out.Name = Name;
    Out.Foot.Center = Center;
    Out.Foot.Half = Half;
    Out.Foot.Yaw = FMath::DegreesToRadians(YawDeg);
    Out.Bottom = Bottom;
    Out.Top = Top;
    Out.bFront = true;
    return Out;
}

int32 Failed(const McpInterior::FVerdict& Verdict, const TCHAR* Rule)
{
    const FIntPoint* Count = Verdict.Tally.Find(Rule);
    return Count ? Count->Y : -1;
}
} // namespace

// Known answers: a bed against the far wall facing the door is in, on the floor, clear of the door and reached at its
// front; a lamp on it rests on it; a piece in the doorway, one floating, two overlapping and one walled off by another
// each break their rule. The layout puts a bed, a desk and a chair at it facing it in a room so that the judge passes it, a
// room too small for two pieces is proved so with fit named, and a piece larger than the room is named alone.
bool FMcpInteriorTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpInterior;
    FRoom Room;
    Room.Min = FVector2D(0.0, 0.0);
    Room.Max = FVector2D(400.0, 300.0);
    Room.Doors.Add(Room.DoorAt(FVector2D(-5.0, 150.0), 90.0));
    TestTrue(TEXT("the door is on the -X wall, opening inward"), Room.Doors[0].Center.Equals(FVector2D(0.0, 150.0)) && Room.Doors[0].Inward.Equals(FVector2D(1.0, 0.0)));

    const FPiece Bed = Piece(TEXT("Bed"), FVector2D(300.0, 150.0), FVector2D(100.0, 80.0), 180.0, 0.0, 50.0);
    FPiece Lamp = Piece(TEXT("Lamp"), FVector2D(330.0, 150.0), FVector2D(10.0, 10.0), 0.0, 50.0, 90.0);
    const FVerdict Good = Judge(Room, {Bed, Lamp});
    TestEqual(TEXT("in the room"), Failed(Good, TEXT("inside")), 0);
    TestEqual(TEXT("the lamp rests on the bed"), Failed(Good, TEXT("supported")), 0);
    TestEqual(TEXT("no overlap: resting is not sharing"), Failed(Good, TEXT("overlap")), 0);
    TestEqual(TEXT("the door is clear"), Failed(Good, TEXT("doors")), 0);

    const FVerdict Bad = Judge(Room, {Bed, Piece(TEXT("Crate"), FVector2D(40.0, 150.0), FVector2D(30.0, 30.0), 0.0, 0.0, 60.0),
                                      Piece(TEXT("Shelf"), FVector2D(250.0, 150.0), FVector2D(30.0, 30.0), 0.0, 40.0, 100.0)});
    TestEqual(TEXT("a crate in the doorway"), Failed(Bad, TEXT("doors")), 1);
    TestEqual(TEXT("a shelf floating"), Failed(Bad, TEXT("supported")), 1);
    TestEqual(TEXT("the shelf in the bed"), Failed(Bad, TEXT("overlap")), 1);

    // Aim: a chair set facing a table off its middle is turned to point straight at it; with a crate where the turn
    // would swing it, it keeps its quarter turn.
    {
        FLayoutSpec Aimed;
        Aimed.Room = Room;
        Aimed.Items = {{TEXT("Table"), FVector2D(30.0, 55.0), EPlace::Any, true}, {TEXT("Chair"), FVector2D(25.0, 25.0), EPlace::Any, true}};
        Aimed.Relations = {{1, 0, TEXT("facing"), 100.0, 45.0, TEXT("Chair facing Table")}};
        TArray<FPose> Poses;
        Poses.SetNum(2);
        Poses[0].Foot = {FVector2D(250.0, 150.0), FVector2D(30.0, 55.0), 0.0};
        Poses[1].Foot = {FVector2D(100.0, 250.0), FVector2D(25.0, 25.0), 0.0};
        TArray<FPose> Turned = Poses;
        Aim(Aimed, Turned);
        TestTrue(FString::Printf(TEXT("the chair points at the table's middle (%.2f deg)"), FMath::RadiansToDegrees(Turned[1].Foot.Yaw)),
                 FMath::IsNearlyEqual(Turned[1].Foot.Yaw, FMath::Atan2(-100.0, 150.0), 1e-6));
        TestTrue(TEXT("the table is not turned"), Turned[0].Foot.Yaw == 0.0);
        Aimed.Obstacles = {{FVector2D(150.0, 212.0), FVector2D(10.0, 10.0), 0.0}};
        Turned = Poses;
        Aim(Aimed, Turned);
        TestTrue(TEXT("with a crate in the swing of its front, it keeps its quarter turn"), Turned[1].Foot.Yaw == 0.0);
    }

    FLayoutSpec Spec;
    Spec.Room = Room;
    Spec.Items = {{TEXT("Bed"), FVector2D(100.0, 80.0), EPlace::Wall, true}, {TEXT("Desk"), FVector2D(30.0, 60.0), EPlace::Wall, true},
                  {TEXT("Chair"), FVector2D(25.0, 25.0), EPlace::Any, false}};
    Spec.Relations = {{2, 1, TEXT("facing"), 100.0, 45.0, TEXT("Chair facing Desk")}, {2, 1, TEXT("near"), 30.0, 45.0, TEXT("Chair near Desk within 30")}};
    const FLayout Made = Solve(Spec);
    TestTrue(FString::Printf(TEXT("a layout (%s)"), *Made.Why), Made.Outcome == EOutcome::Layout && Made.Chosen.Num() == 3);
    if (Made.Outcome == EOutcome::Layout)
    {
        TArray<FPiece> Laid;
        for (int32 Index = 0; Index < 3; ++Index)
        {
            Laid.Add(Piece(*Spec.Items[Index].Name, Made.Chosen[Index].Foot.Center, Made.Chosen[Index].Foot.Half, FMath::RadiansToDegrees(Made.Chosen[Index].Foot.Yaw), 0.0, 80.0));
        }
        Laid[2].bObstacle = true; // pulled out to sit on, it is not walked up to
        const FVerdict Judged = Judge(Room, Laid);
        for (const TCHAR* Rule : {TEXT("inside"), TEXT("overlap"), TEXT("supported"), TEXT("doors")})
        {
            TestEqual(FString::Printf(TEXT("the layout passes %s"), Rule), Failed(Judged, Rule), 0);
        }
        double Off = 0.0;
        TestTrue(TEXT("the chair faces the desk"), McpBoxSat::Faces(Laid[2].Foot, Laid[1].Foot, FMath::DegreesToRadians(20.0), Off));
        TestTrue(FString::Printf(TEXT("the desk's centre within 45 degrees of the chair's front (%.1f)"), FMath::RadiansToDegrees(Off)), Off <= FMath::DegreesToRadians(45.0) + 1e-6);
        TestTrue(TEXT("the chair is near the desk"), McpBoxSat::Separation(Laid[2].Foot, Laid[1].Foot) <= 30.0);
        TestTrue(TEXT("the bed's back is to a wall"), McpBoxSat::Outside(Laid[0].Foot, Room.Footprint()) <= 0.5);
    }

    // The walk's oracle on a room split by a wall with a gap at its top: a cabinet in the gap cuts the bed off, so a cut
    // goes back naming the floor walked and the blocks beside it (and that floor grown on toward the bed); the cabinet
    // moved off, the bed is walked to.
    FLayoutSpec Split;
    Split.Room = Room;
    Split.Room.Max = FVector2D(600.0, 300.0);
    Split.Room.WalkwayCm = 114.0;
    McpBoxSat::FFootprint Wall;
    Wall.Center = FVector2D(260.0, 75.0);
    Wall.Half = FVector2D(10.0, 75.0);
    Split.Obstacles = {Wall};
    Split.Items = {{TEXT("Bed"), FVector2D(100.0, 80.0), EPlace::Any, true}, {TEXT("Cabinet"), FVector2D(20.0, 75.0), EPlace::Any, false}};
    const FWalk Grid = WalkGrid(Split, 600, 300);
    const FBuilt Built = Build(Split, {}, Grid);
    const auto Laid = [&](int32 CabinetX, int32 CabinetY) {
        McpCpSat::FResult R;
        R.Values.Init(0, Built.M.NumVars());
        R.Values[Built.X[0]] = 400; // the bed's back to the far wall, facing -X: its zone 114 cm before x = 400
        R.Values[Built.Y[0]] = 70;
        R.Values[Built.R[0][2]] = 1;
        R.Values[Built.ReachOf[0]] = 1;
        const TArray<int32>& Z = Built.Zone[0];
        R.Values[Z[0]] = 286, R.Values[Z[1]] = 400, R.Values[Z[2]] = 70, R.Values[Z[3]] = 230;
        R.Values[Built.X[1]] = CabinetX;
        R.Values[Built.Y[1]] = CabinetY;
        R.Values[Built.R[1][0]] = 1;
        return R;
    };
    TArray<FWalkCut> WalkCuts;
    TestTrue(TEXT("the walk grid is on"), Grid.IsOn());
    TestFalse(TEXT("a cabinet in the gap cuts the bed off"), Walks(Built, Split, Grid, Laid(270, 150), WalkCuts));
    TestTrue(TEXT("a cut for the bed on the floor walked, with a way out of it"),
             WalkCuts.Num() > 0 && WalkCuts[0].Item == 0 && WalkCuts[0].Exits.Num() > 0 && WalkCuts[0].Inside.Num() > 0);
    // Then the same cut on that floor grown a walkway at a time past the cabinet, up to the one that meets the bed's zone.
    const FIntRect BedZone(286, 70, 400, 230);
    TestTrue(TEXT("grown cuts for the bed, the last meeting its zone"), WalkCuts.Num() > 1 && !WalkCuts.ContainsByPredicate([](const FWalkCut& Cut) { return Cut.Item != 0; })
             && WalkCuts.Last().Inside.ContainsByPredicate([&](const FIntRect& Box) { return FWalk::Meets(Box, BedZone); })
             && !WalkCuts[0].Inside.ContainsByPredicate([&](const FIntRect& Box) { return FWalk::Meets(Box, BedZone); }));
    TArray<FWalkCut> NoCuts;
    TestTrue(TEXT("the cabinet off the way in, the bed is walked to"), Walks(Built, Split, Grid, Laid(150, 0), NoCuts) && NoCuts.Num() == 0);
    // With the cut in the model, CP-SAT's layout is walked.
    const FLayout Walked = Solve(Split);
    TestTrue(FString::Printf(TEXT("the split room is laid (%s)"), *Walked.Why), Walked.Outcome == EOutcome::Layout);

    FLayoutSpec Crowded = Spec;
    Crowded.Relations.Reset();
    Crowded.Items = {{TEXT("A"), FVector2D(150.0, 120.0), EPlace::Any, false}, {TEXT("B"), FVector2D(150.0, 120.0), EPlace::Any, false}};
    const FLayout None = Solve(Crowded);
    TestTrue(FString::Printf(TEXT("two 300 cm pieces in a 400 cm room: impossible, fit named (%s)"), *None.Why), None.Outcome == EOutcome::Impossible && None.Conflict.Contains(TEXT("fit")));

    Crowded.Items = {{TEXT("Big"), FVector2D(250.0, 250.0), EPlace::Any, true}};
    const FLayout Large = Solve(Crowded);
    TestTrue(TEXT("a piece larger than the room is named alone"), Large.Outcome == EOutcome::Impossible && Large.Conflict == TArray<FString>{TEXT("size(0)")});
    TestEqual(TEXT("fit and size are never loosened: no correction"), Correct(Crowded, {}, {}, 0, 3, 5.0).Num(), 0);

    // Corrections: an armchair walked to at its front, facing a table and within 40 cm of it, holds no layout (a 60 cm
    // walkway before it). The cheapest correction loosens near alone (a walkway further); blocked, the next walks to it
    // at a side; each is a room that holds as corrected.
    FLayoutSpec Lounge;
    Lounge.Room = Room;
    Lounge.Items = {{TEXT("Table"), FVector2D(30.0, 55.0), EPlace::Any, true}, {TEXT("Armchair"), FVector2D(40.0, 40.0), EPlace::Any, true}};
    Lounge.Relations = {{1, 0, TEXT("facing"), 100.0, 45.0, TEXT("Armchair facing Table")}, {1, 0, TEXT("near"), 40.0, 45.0, TEXT("Armchair near Table within 40")}};
    TestTrue(TEXT("the lounge as asked holds no layout"), Solve(Lounge).Outcome == EOutcome::Impossible);
    const TArray<FCorrection> Fixes = Correct(Lounge, {}, {}, 0, 2, 10.0);
    TestEqual(TEXT("two corrections"), Fixes.Num(), 2);
    if (Fixes.Num() == 2)
    {
        TestTrue(TEXT("the cheapest loosens near alone"), Fixes[0].Changes.Num() == 1 && Fixes[0].Changes.FindRef(TEXT("relation(1)")) == EChange::Loosened && Fixes[0].Cost == 2 && Fixes[0].bCheapest);
        TestTrue(TEXT("the next walks to it at a side"), Fixes[1].Changes.Num() == 1 && Fixes[1].Changes.FindRef(TEXT("reach(1)")) == EChange::Loosened && Fixes[1].Cost == 3);
        TestTrue(TEXT("corrected, near is a walkway further"), Fixes[0].Spec.Relations[1].Within == 100.0 && Fixes[0].Relations[1] == TEXT("Armchair near Table within 100"));
        TestTrue(TEXT("each holds as corrected"), Solve(Fixes[0].Spec).Outcome == EOutcome::Layout && Solve(Fixes[1].Spec).Outcome == EOutcome::Layout);
        // Started from the layout its search found (the call's layoutHint), the corrected room lays that layout again.
        const FLayout Again = Solve(Fixes[0].Spec, {}, Fixes[0].Layout.Chosen, nullptr, false);
        TestTrue(TEXT("laid again from its hint"), Again.Outcome == EOutcome::Layout && Again.Chosen.Num() == 2 && Again.Chosen[0].Corner == Fixes[0].Layout.Chosen[0].Corner && Again.Chosen[1].Turn == Fixes[0].Layout.Chosen[1].Turn);
    }

    // The brief: each user rule entailed by the rules checked, on the lattice or proved on the model, or named.
    FLayoutSpec Facing = Lounge;
    Facing.Relations = {Lounge.Relations[0]};
    TArray<FAsked> Names;
    for (int32 I = 0; I < 2; ++I)
    {
        Names.AddDefaulted_GetRef().Name = Facing.Items[I].Name;
        Names.Last().Floor = I;
    }
    const auto Rule = [](const TCHAR* Kind, double Within, EPlace Place = EPlace::Any) {
        FBriefRule R{Kind, FString(Kind) == TEXT("place") ? TEXT("Table") : TEXT("Armchair"), FString(Kind) == TEXT("place") ? FString() : FString(TEXT("Table")), Place};
        R.Within = Within;
        R.Text = FString::Printf(TEXT("%s %g"), Kind, Within);
        return R;
    };
    const TArray<FBriefRule> Checked{Rule(TEXT("facing"), 45.0), Rule(TEXT("near"), 100.0), Rule(TEXT("place"), 0.0, EPlace::Corner)};
    const TArray<FBriefCheck> Brief = Entail({Rule(TEXT("near"), 150.0), Rule(TEXT("near"), 40.0), Rule(TEXT("place"), 0.0, EPlace::Wall)}, Checked, &Facing, &Names);
    const TArray<FBriefCheck> Wide = Entail({Rule(TEXT("near"), 700.0)}, {Checked[0]}, &Facing, &Names);
    TestTrue(TEXT("near within 100 entails within 150 on the lattice"), Brief[0].bEntailed && Brief[0].Decided == TEXT("lattice"));
    TestTrue(TEXT("but not within 40: a room holding the rules checked breaks it"), !Brief[1].bEntailed && Brief[1].Decided == TEXT("model") && Brief[1].AsChecked == TEXT("near 100"));
    TestTrue(TEXT("a corner entails a wall"), Brief[2].bEntailed && Brief[2].Decided == TEXT("lattice"));
    TestTrue(TEXT("near within 700, checked by no rule, is proved on the model: the room holds no gap so wide"), Wide[0].bEntailed && Wide[0].Decided == TEXT("model") && Wide[0].AsChecked == TEXT("dropped"));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpInteriorBriefPinTest, "EngineWire.Environment.Interior.BriefPin",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: near asks more than 0 and at most MaxNearCm; a call with no brief pins nothing; a brief joins the one
// pinned for its room; a join past MaxBriefRules is refused and leaves the pinned brief as it was; briefReset drops it.
bool FMcpInteriorBriefPinTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpInterior;
    const auto Payload = [](const TArray<FString>& Relations, bool bReset) {
        const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>(), Brief = MakeShared<FJsonObject>();
        TArray<TSharedPtr<FJsonValue>> Values;
        for (const FString& Text : Relations) Values.Add(MakeShared<FJsonValueString>(Text));
        Brief->SetArrayField(TEXT("relations"), Values);
        Out->SetObjectField(TEXT("brief"), Brief);
        Out->SetStringField(TEXT("roomActor"), TEXT("BriefPinTestFloor"));
        Out->SetBoolField(TEXT("briefReset"), bReset);
        return Out;
    };
    TArray<FBriefRule> Given, Pinned;
    FString Why;
    TestFalse(TEXT("near within past MaxNearCm is no rule"), ReadBrief(Payload({TEXT("a near b within 1e9")}, false), Given, Why));
    TestFalse(TEXT("near within 0 is no rule"), ReadBrief(Payload({TEXT("a near b within 0")}, false), Given, Why));
    FRoom Room;
    TestTrue(TEXT("a call with no brief"), PinBrief(nullptr, Room, Payload({}, true), {}, Pinned, Why));
    TestEqual(TEXT("pins nothing"), Pinned.Num(), 0);
    Given.Reset();
    TestTrue(TEXT("two rules read"), ReadBrief(Payload({TEXT("a near b within 80"), TEXT("a facing b")}, false), Given, Why) && Given.Num() == 2);
    TestTrue(TEXT("and pinned"), PinBrief(nullptr, Room, Payload({}, false), Given, Pinned, Why) && Pinned.Num() == 2);
    TArray<FString> Many;
    for (int32 Index = 0; Index < MaxBriefRules; ++Index) Many.Add(FString::Printf(TEXT("c near d within %d"), Index + 1));
    TArray<FBriefRule> More;
    TestTrue(TEXT("a brief of MaxBriefRules rules read"), ReadBrief(Payload(Many, false), More, Why) && More.Num() == MaxBriefRules);
    TestFalse(TEXT("joined with the pinned one it is refused"), PinBrief(nullptr, Room, Payload({}, false), More, Pinned, Why));
    TestTrue(TEXT("and the pinned brief is left as it was"), PinBrief(nullptr, Room, Payload({}, false), {}, Pinned, Why) && Pinned.Num() == 2);
    TestTrue(TEXT("briefReset drops it, so the brief alone is pinned"), PinBrief(nullptr, Room, Payload({}, true), More, Pinned, Why) && Pinned.Num() == MaxBriefRules);
    TestTrue(TEXT("and reset with nothing pins nothing"), PinBrief(nullptr, Room, Payload({}, true), {}, Pinned, Why) && Pinned.Num() == 0);
    return true;
}
#endif
