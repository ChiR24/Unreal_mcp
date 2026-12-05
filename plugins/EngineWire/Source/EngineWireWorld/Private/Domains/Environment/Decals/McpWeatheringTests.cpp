// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Environment/Decals/McpWeathering.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatheringTest, "EngineWire.Environment.Weathering",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: water runs straight down a wall, down the slope of a roof, stands on a floor and drips from a ceiling;
// a cell is a place and a face, so the two sides of a thin wall never share one; the spots are the most gathered, held
// to their share and spaced; a decal square to its surface faces it at 0 degrees; wear is laid by the collapse.
bool FMcpWeatheringTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpWeathering;
    TestTrue(TEXT("down a wall"), Downhill(FVector(1.0, 0.0, 0.0)).Equals(FVector(0.0, 0.0, -1.0), 1e-9));
    const FVector Roof = Downhill(FVector(1.0, 0.0, 1.0).GetSafeNormal(), 0.9);
    TestTrue(TEXT("down a 45 degree roof, away from its ridge"), Roof.Equals(FVector(1.0, 0.0, -1.0).GetSafeNormal(), 1e-9));
    TestTrue(TEXT("a floor holds it"), Downhill(FVector::UpVector).IsZero());
    TestTrue(TEXT("a ceiling drips"), Downhill(-FVector::UpVector).Equals(FVector(0.0, 0.0, -1.0), 1e-9));

    FBins Bins;
    Bins.CellCm = 100.0;
    TestNotEqual(TEXT("the two faces of a thin wall are two cells"), Bins.Key(FVector(10.0, 0.0, 0.0), FVector(1.0, 0.0, 0.0)), Bins.Key(FVector(10.0, 0.0, 0.0), FVector(-1.0, 0.0, 0.0)));
    TestEqual(TEXT("one place on one face is one cell"), Bins.Key(FVector(10.0, 20.0, 30.0), FVector::UpVector), Bins.Key(FVector(90.0, 80.0, 70.0), FVector::UpVector));
    for (int32 Index = 0; Index < 10; ++Index)
    {
        Bins.Deposit(FVector(50.0, 50.0, 50.0), FVector::UpVector, 1.0, nullptr);     // 10 in the first cell
    }
    for (int32 Index = 0; Index < 6; ++Index)
    {
        Bins.Deposit(FVector(150.0, 50.0, 50.0), FVector::UpVector, 1.0, nullptr);    // 6 a metre along
    }
    Bins.Deposit(FVector(550.0, 50.0, 50.0), FVector::UpVector, 1.0, nullptr);        // 1 five metres along
    TestEqual(TEXT("the most gathered"), Bins.MaxAmount(), 10.0);
    const TArray<FSpot> Close = Pick(Bins, 0.0, 50.0, 10);
    TestTrue(TEXT("most first, all three when spacing allows"), Close.Num() == 3 && Close[0].Share == 1.0 && FMath::IsNearlyEqual(Close[1].Share, 0.6));
    const TArray<FSpot> Spaced = Pick(Bins, 0.0, 200.0, 10);
    TestTrue(TEXT("two metres apart drops the one a metre from the first"), Spaced.Num() == 2 && Spaced[1].Position.X == 550.0);
    TestEqual(TEXT("a share of a half keeps the first two"), Pick(Bins, 0.5, 50.0, 10).Num(), 2);
    TestEqual(TEXT("count caps it"), Pick(Bins, 0.0, 50.0, 1).Num(), 1);
    TestEqual(TEXT("square to its surface"), FacingDeg(FVector(0.0, 0.0, -1.0), FVector::UpVector), 0.0, 1e-9);
    TestEqual(TEXT("glancing"), FacingDeg(FVector(0.0, 0.0, -1.0), FVector(1.0, 0.0, 0.0)), 90.0, 1e-9);

    // Wear by the collapse: rain gathered in cells 0, 2 and (half as much) 1 of a floor; streaks required at full share,
    // allowed from 0.3, never side by side. Cells 0 and 2 take a streak, cell 1 between them stays clean; with streaks
    // required in two cells side by side the wear cannot be laid.
    TMap<EAgent, FBins> Traced;
    FBins& Rain = Traced.Add(EAgent::Rain);
    Rain.CellCm = 100.0;
    for (const double X : {50.0, 50.0, 150.0, 250.0, 250.0})
    {
        Rain.Deposit(FVector(X, 50.0, 0.0), FVector::UpVector, 1.0, nullptr);
    }
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    TSharedPtr<FJsonObject> Layer = MakeShared<FJsonObject>(), WearJson = MakeShared<FJsonObject>();
    Layer->SetStringField(TEXT("name"), TEXT("streak"));
    Layer->SetNumberField(TEXT("requireShare"), 1.0);
    WearJson->SetNumberField(TEXT("cellCm"), 100.0);
    WearJson->SetArrayField(TEXT("apart"), {MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(TEXT("streak")), MakeShared<FJsonValueString>(TEXT("streak"))})});
    Payload->SetArrayField(TEXT("layers"), {MakeShared<FJsonValueObject>(Layer)});
    Payload->SetObjectField(TEXT("wear"), WearJson);
    FWearSpec Wear;
    bool bAsked = false;
    FString Why;
    TestTrue(TEXT("the wear reads"), ReadWear(Payload, Wear, bAsked, Why) && bAsked);
    const FWearPlan Plan = LayWear(Wear, Traced, FPlatformTime::Seconds() + 5.0);
    TestTrue(TEXT("laid"), Plan.bSolved && Plan.Planes == 1 && Plan.Cells == 3 && Plan.Required == 2);
    TestTrue(TEXT("a streak on each end, the middle clean"), Plan.Spots.Num() == 1 && Plan.Spots[0].Num() == 2 && Plan.Spots[0].ContainsByPredicate([](const FSpot& Spot) { return Spot.Position.X == 250.0; }));
    Rain.Deposit(FVector(150.0, 50.0, 0.0), FVector::UpVector, 1.0, nullptr);
    TestFalse(TEXT("streaks required side by side, kept apart: unsolvable"), LayWear(Wear, Traced, FPlatformTime::Seconds() + 5.0).bSolved);
    TestEqual(TEXT("one cell, two points"), CellOf(FVector(10.0, 20.0, 0.0), FVector::UpVector, 100.0), CellOf(FVector(90.0, 80.0, 0.0), FVector::UpVector, 100.0));
    return true;
}
#endif
