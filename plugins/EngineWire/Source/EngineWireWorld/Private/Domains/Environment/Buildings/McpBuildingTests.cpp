// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Buildings/McpBuilding.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuildingTest, "EngineWire.Environment.Building.KnownAnswers",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a block's lots tile it within their limits; a solid piece beside an empty cell leaves its faces open
// (one listed per face, from the piece); a footprint's storey cells are filled and nothing stands outside it.
bool FMcpBuildingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpBuilding;
    using namespace McpModuleKit;
    {
        const FLot Block{FVector2D(1000.0, -500.0), FVector2D(4000.0, 2500.0), 0.3};
        const TArray<FLot> Lots = SplitLots(Block, 4000000.0, 1200.0, 500.0, 7);
        double Area = 0.0;
        bool bLimits = Lots.Num() > 1;
        for (const FLot& Lot : Lots)
        {
            Area += 4.0 * Lot.Half.X * Lot.Half.Y;
            bLimits &= 4.0 * Lot.Half.X * Lot.Half.Y <= 4000000.0 + 1.0 || FMath::Max(Lot.Half.X, Lot.Half.Y) * 2.0 < 2400.0;
            bLimits &= FMath::Min(Lot.Half.X, Lot.Half.Y) * 2.0 >= 1200.0 - 1e-6;
            // Inside the block less its street: the lot's centre within the inner half sizes, in the block's frame.
            const FVector2D Local = (Lot.Centre - Block.Centre).GetRotated(-FMath::RadiansToDegrees(Block.Yaw));
            bLimits &= FMath::Abs(Local.X) + Lot.Half.X <= 3500.0 + 1e-6 && FMath::Abs(Local.Y) + Lot.Half.Y <= 2000.0 + 1e-6;
        }
        TestEqual(TEXT("the lots tile the block less its street"), Area, 7000.0 * 4000.0, 1.0);
        TestTrue(TEXT("each lot within its limits"), bLimits);
    }
    FModuleVariant Solid, Empty;
    Solid.Module = 0;
    for (int32 Side = 0; Side < 6; ++Side)
    {
        for (int32 V = 0; V < ProfileSide; ++V)
        {
            for (int32 U = 0; U < ProfileSide; ++U)
            {
                Solid.Faces[Side].Set(U, V);
            }
        }
    }
    {
        FModuleProblem In;
        In.Size = FIntVector(2, 1, 1);
        In.Variants = {Solid, Empty};
        const TArray<FFaceIssue> Issues = FaceIssues(In, {0, 1});
        TestEqual(TEXT("a solid beside an empty cell: five faces open (four on the closed outside, one on the empty cell)"), Issues.Num(), 5);
        TestEqual(TEXT("all gaps"), Issues.FilterByPredicate([](const FFaceIssue& Issue) { return !Issue.bGap; }).Num(), 0);
        TestEqual(TEXT("OpenFaces counts the empty cell's side too"), OpenFaces(In, {0, 1}), 6);
        MarkEmptyColumns(In, {0, 1});
        TestEqual(TEXT("an empty column is the outside: its side is judged closed like the rest"), FaceIssues(In, {0, 1}).Num(), 5);
        TestEqual(TEXT("and counted once"), OpenFaces(In, {0, 1}), 5);
    }
    {
        // Solid cubes on an L with every side open: solvable only because the missing corner is the outside.
        McpModuleAssembly::FModuleRequest Request;
        Request.In.Variants = {Solid, Empty};
        for (int32 Side = 0; Side < 6; ++Side)
        {
            Request.In.OpenSide[Side] = true;
        }
        Constrain(Request, {FPieceRule()}, FIntPoint(2, 2), {1, 1, 1, 0}, 1, 0);
        const FModuleLayout Layout = Solve(Request.In);
        TestTrue(TEXT("an L of solid cubes is solved"), Layout.bSolved && Layout.Placed.Num() == 4 && Layout.Placed[3] == 1 && Layout.Placed[0] == 0);
        TestEqual(TEXT("with no face open"), Layout.bSolved ? OpenFaces(Request.In, Layout.Placed) : -1, 0);
    }
    {
        // A piece whose faces are air (a post standing mid-cell) fits beside anything: only the cell rules decide.
        FModuleVariant Post;
        Post.Module = 0;
        McpModuleAssembly::FModuleRequest Request;
        Request.In.Variants = {Post, Empty};
        for (int32 Side = 0; Side < 6; ++Side)
        {
            Request.In.OpenSide[Side] = true;
        }
        const TArray<uint8> Mask = {1, 1, 0, 1, 1, 0};
        Constrain(Request, {FPieceRule()}, FIntPoint(3, 2), Mask, 2, 1);
        const FModuleLayout Layout = Solve(Request.In);
        int32 Pieces = 0, Outside = 0;
        for (int32 Cell = 0; Cell < Layout.Placed.Num(); ++Cell)
        {
            const bool bPiece = Request.In.Variants[Layout.Placed[Cell]].Module != INDEX_NONE;
            Pieces += bPiece ? 1 : 0;
            Outside += bPiece && Mask[Cell % 6] == 0 ? 1 : 0;
        }
        TestTrue(TEXT("solved"), Layout.bSolved);
        TestEqual(TEXT("two storeys of four cells, the roof layer left empty (no roof piece)"), Pieces, 8);
        TestEqual(TEXT("nothing outside the footprint"), Outside, 0);
    }
    return true;
}
#endif
