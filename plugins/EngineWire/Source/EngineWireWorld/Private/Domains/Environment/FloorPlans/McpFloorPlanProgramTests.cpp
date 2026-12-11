// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/FloorPlans/McpFloorPlan.h"
#include "Domains/Environment/FloorPlans/McpFloorPlanProgram.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFloorPlanProgramTest, "EngineWire.Environment.FloorPlan.Program",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TSharedPtr<FJsonObject> Parse(const FString& Text)
{
    TSharedPtr<FJsonObject> Out;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Out);
    return Out;
}

// One storey of 10 x 8 m: five rooms whose areas sum to it, two doors asked, the entrance in the hall's -Y wall.
const TCHAR* const Bungalow = TEXT(R"({"thicknessCm": 20, "program": {"footprint": {"x": 1000, "y": 800}, "budgetSeconds": 20,
  "rooms": [{"name": "Hall", "areaM2": 12, "outside": true}, {"name": "Kitchen", "areaM2": 14, "outside": true},
            {"name": "Living", "areaM2": 30, "outside": true}, {"name": "Bath", "areaM2": 6}, {"name": "Bed", "areaM2": 18, "outside": true}],
  "adjacent": [["Hall", "Kitchen"], ["Hall", "Living"]], "entrance": {"room": "Hall", "side": "-Y"}}})");

// Two storeys of 12 x 8 m joined by a flight from the living room to the landing.
const TCHAR* const House = TEXT(R"({"thicknessCm": 20, "program": {"footprint": {"x": 1200, "y": 800}, "budgetSeconds": 30,
  "rooms": [{"name": "Hall", "areaM2": 20, "outside": true}, {"name": "Living", "areaM2": 44, "outside": true}, {"name": "Kitchen", "areaM2": 32, "outside": true},
            {"name": "Landing", "storey": 1, "areaM2": 30}, {"name": "Bed1", "storey": 1, "areaM2": 26, "outside": true},
            {"name": "Bed2", "storey": 1, "areaM2": 24, "outside": true}, {"name": "Bath", "storey": 1, "areaM2": 16}],
  "adjacent": [["Hall", "Living"]], "entrance": {"room": "Hall"}, "stairs": [{"from": "Living", "to": "Landing"}]}})");

int32 SharedCells(const FIntRect& P, const FIntRect& Q)
{
    if (P.Max.X == Q.Min.X || Q.Max.X == P.Min.X) return FMath::Max(0, FMath::Min(P.Max.Y, Q.Max.Y) - FMath::Max(P.Min.Y, Q.Min.Y));
    if (P.Max.Y == Q.Min.Y || Q.Max.Y == P.Min.Y) return FMath::Max(0, FMath::Min(P.Max.X, Q.Max.X) - FMath::Max(P.Min.X, Q.Min.X));
    return 0;
}
} // namespace

bool FMcpFloorPlanProgramTest::RunTest(const FString& Parameters)
{
    // Inside the test only: at file scope it would reach every file built in the same unit.
    using namespace McpFloorPlan;
    for (const TCHAR* const Text : {Bungalow, House})
    {
        const TSharedPtr<FJsonObject> Payload = Parse(Text);
        Program::FAsk Ask;
        FString Why, Code;
        if (!TestTrue(TEXT("the program reads"), Program::ReadAsk(Payload->GetObjectField(TEXT("program")), 20.0, Ask, Why))) { AddError(Why); return false; }
        Ask.Door = 120.0;
        Ask.Flight = 160.0; // the default agent's door and open flight
        const Program::FLaid Laid = Program::Lay(Ask);
        if (!TestTrue(TEXT("CP-SAT lays the program"), Laid.bLaid)) { AddError(Laid.Why); return false; }
        const int32 Wc = FMath::FloorToInt(Ask.Footprint.X / Ask.Grid), Hc = FMath::FloorToInt(Ask.Footprint.Y / Ask.Grid);
        const FIntRect Whole(0, 0, Wc, Hc);
        const int32 Door = Ask.Cells(Ask.Door + 2.0 * Ask.Thickness);
        for (int32 S = 0; S < Ask.Heights.Num(); ++S)
        {
            int64 Sum = 0;
            for (int32 I = 0; I < Ask.Rooms.Num(); ++I)
            {
                if (Ask.Rooms[I].Storey != S) continue;
                const FIntRect& R = Laid.Rects[I];
                Sum += R.Area();
                TestTrue(FString::Printf(TEXT("%s lies in the footprint"), *Ask.Rooms[I].Name), R.Min.X >= 0 && R.Min.Y >= 0 && R.Max.X <= Wc && R.Max.Y <= Hc);
                const double Area = R.Area() * Ask.Grid * Ask.Grid;
                TestTrue(FString::Printf(TEXT("%s's area within its bounds"), *Ask.Rooms[I].Name), Area >= Ask.Rooms[I].MinArea - 1.0 && Area <= Ask.Rooms[I].MaxArea + 1.0);
                TestTrue(FString::Printf(TEXT("%s's sides at least its shortest"), *Ask.Rooms[I].Name), FMath::Min(R.Width(), R.Height()) * Ask.Grid >= Ask.Rooms[I].MinSide - 1.0);
                if (Ask.Rooms[I].bOutside)
                {
                    const int32 Side = Laid.OuterSide[I];
                    TestTrue(FString::Printf(TEXT("%s holds an outer wall"), *Ask.Rooms[I].Name), Side == 0 ? R.Max.X == Wc : Side == 1 ? R.Min.X == 0 : Side == 2 ? R.Max.Y == Hc : Side == 3 && R.Min.Y == 0);
                }
                for (int32 J = I + 1; J < Ask.Rooms.Num(); ++J)
                {
                    if (Ask.Rooms[J].Storey == S) TestFalse(TEXT("no two rooms of a storey overlap"), R.Intersect(Laid.Rects[J]));
                }
            }
            TestEqual(TEXT("each storey tiles the footprint"), Sum, int64(Whole.Area()));
        }
        for (const FIntPoint& Pair : Ask.Adjacent) TestTrue(TEXT("each pair asked shares a wall a door wide"), SharedCells(Laid.Rects[Pair.X], Laid.Rects[Pair.Y]) >= Door);
        for (const FIntPoint& D : Laid.Doors) TestTrue(TEXT("each door stands in a wall a door wide"), SharedCells(Laid.Rects[D.X], Laid.Rects[D.Y]) >= Door);
        const FIntRect& Front = Laid.Rects[Ask.Entrance];
        TestTrue(TEXT("the entrance is in an outer wall"), Laid.EntranceSide == 0 ? Front.Max.X == Wc : Laid.EntranceSide == 1 ? Front.Min.X == 0 : Laid.EntranceSide == 2 ? Front.Max.Y == Hc : Front.Min.Y == 0);
        if (Ask.EntranceSide != INDEX_NONE) TestEqual(TEXT("the entrance on the side asked"), Laid.EntranceSide, Ask.EntranceSide);
        // The plan it is written into reads, and its doors, windows and flights are placed by the plan's own rules.
        TSharedPtr<FJsonObject> Stated, Layout;
        if (!TestTrue(TEXT("the program is written into a plan"), LayProgram(Payload, 120.0, 160.0, Stated, Layout, Why, Code))) { AddError(Why); return false; }
        FPlan Plan;
        if (!TestTrue(TEXT("the laid plan reads"), ReadPlan(Stated, Plan, Why, Code))) { AddError(Why); return false; }
        Plan.Passage = 114.0;
        for (FOpening& O : Plan.Openings) O.Width = O.bAgentWidth ? FMath::Max(O.Width, 120.0) : O.Width;
        for (FStair& S : Plan.Stairs) S.Width = S.bAgentWidth ? FMath::Max(S.Width, 160.0) : S.Width;
        TestTrue(FString::Printf(TEXT("its openings fit (%s)"), *Why), PlaceOpenings(Plan, Why));
        TestTrue(FString::Printf(TEXT("its flights fit (%s)"), *Why), PlaceStairs(Plan, Why));
        TestEqual(TEXT("the layout names the solver"), Layout->GetStringField(TEXT("solver")), FString(TEXT("cp-sat")));
    }
    // A shortest side the footprint cannot hold: CP-SAT proves it infeasible.
    {
        const TSharedPtr<FJsonObject> Payload = Parse(Bungalow);
        Program::FAsk Ask;
        FString Why;
        TestTrue(TEXT("the program reads"), Program::ReadAsk(Payload->GetObjectField(TEXT("program")), 20.0, Ask, Why));
        Ask.Rooms[3].MinSide = 900.0;
        const Program::FLaid Laid = Program::Lay(Ask);
        TestTrue(TEXT("a side longer than the footprint is infeasible"), !Laid.bLaid && Laid.bInfeasible);
    }
    // Rooms whose areas cannot fill the footprint are refused before the solver.
    {
        const TSharedPtr<FJsonObject> Payload = Parse(Bungalow);
        Payload->GetObjectField(TEXT("program"))->GetArrayField(TEXT("rooms"))[2]->AsObject()->SetNumberField(TEXT("areaM2"), 60.0);
        Program::FAsk Ask;
        FString Why;
        TestFalse(TEXT("rooms too large for the footprint are refused"), Program::ReadAsk(Payload->GetObjectField(TEXT("program")), 20.0, Ask, Why));
        TestTrue(TEXT("the refusal says why"), Why.Contains(TEXT("fill")));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpFloorPlanProgramReadTest, "EngineWire.Environment.FloorPlan.Program.Read",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a 6 x 5 m single room reads; a seed past 32 bits, a storey that is no whole number, a room larger than
// the footprint, a shortest side longer than it, a storey 1 km tall and a flight wider than the footprint are each
// refused before any is counted in grid cells; a most area past the floor reads as the floor.
bool FMcpFloorPlanProgramReadTest::RunTest(const FString& Parameters)
{
    using namespace McpFloorPlan;
    const auto Reads = [](const FString& Text, Program::FAsk& Ask, FString& Why) {
        const TSharedPtr<FJsonObject> Payload = Parse(FString(TEXT(R"({"program": {"footprint": {"x": 600, "y": 500}, )")) + Text + TEXT("}}"));
        return Payload.IsValid() && Program::ReadAsk(Payload->GetObjectField(TEXT("program")), 20.0, Ask, Why);
    };
    Program::FAsk Ask, Wide;
    FString Why;
    TestTrue(TEXT("one room filling the footprint reads"), Reads(TEXT(R"("rooms": [{"name": "Hall", "areaM2": 30}])"), Ask, Why));
    TestTrue(TEXT("its most area past the floor reads as the floor"), Reads(TEXT(R"("rooms": [{"name": "Hall", "areaM2": 30, "maxAreaM2": 1e300}])"), Wide, Why) &&
                                                                         Wide.Rooms.Num() == 1 && FMath::IsNearlyEqual(Wide.Rooms[0].MaxArea, 300000.0));
    const TCHAR* const Refused[] = {
        TEXT(R"("seed": 1099511627776, "rooms": [{"name": "Hall", "areaM2": 30}])"),
        TEXT(R"("rooms": [{"name": "Hall", "areaM2": 30, "storey": 0.5}])"),
        TEXT(R"("rooms": [{"name": "Hall", "areaM2": 1e300, "minAreaM2": 1}])"),
        TEXT(R"("rooms": [{"name": "Hall", "areaM2": 30, "minSideCm": 1e300}])"),
        TEXT(R"("storeys": [{"heightCm": 100000}], "rooms": [{"name": "Hall", "areaM2": 30}])"),
        TEXT(R"("rooms": [{"name": "Hall", "areaM2": 30}, {"name": "Up", "storey": 1, "areaM2": 30}], "stairs": [{"from": "Hall", "to": "Up", "widthCm": 1e300}])"),
    };
    for (const TCHAR* const Text : Refused)
    {
        Program::FAsk Bad;
        Why.Reset();
        TestFalse(FString::Printf(TEXT("refused: %s"), Text), Reads(Text, Bad, Why));
        TestFalse(TEXT("and the refusal says why"), Why.IsEmpty());
    }
    return true;
}
#endif
