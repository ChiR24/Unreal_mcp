// Copyright (c) 2025 EngineWire Contributors
//
// audit_vehicle's wheel-state guard (McpVehicleAudit.h, ReadWheelStates): Chaos's GetWheelState indexes its wheel states
// unchecked, and Chaos holds none until it creates the car's physics vehicle in a game world. A wheeled movement
// component that never did (made here outside any world, as a car Chaos refused is in Play) is read without a single
// GetWheelState call: nothing measured, no load taken, and the reason counts the states held against the car's wheels.
//
// compile_vehicle's tuning of a LateralSlipGraph read off a wheel (McpVehicleTune.h, Tuned): the stiffness scale moves
// the graph's slope at no slip and not its peak, and the friction scale its peak and not its slope, so an axle whose
// grip the graph's peak caps keeps the limit the friction pass gave it whatever the stiffness balance. The graph rises
// to 3000 at 8 degrees and falls to 2400 at 20, sampled where Chaos samples it; the peaks are met to Chaos's sampling
// (1 % here), the stretched slope exactly where the stretch stays on the first segment. The tuning's own model of a
// stiffness scale on the friction-tuned graph (SlipForce with a scale) is the graph that is written, to rounding.

#include "Vehicle/McpVehicleAudit.h"
#include "Vehicle/McpVehicleTune.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleWheelStatesTest, "EngineWire.Physics.Vehicle.WheelStates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleGraphTuningTest, "EngineWire.Physics.Vehicle.GraphTuning", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpVehicleWheelStatesTest::RunTest(const FString& Parameters)
{
    UClass* Wheeled = FindObject<UClass>(nullptr, TEXT("/Script/ChaosVehicles.ChaosWheeledVehicleMovementComponent"));
    if (!Wheeled)
    {
        AddInfo(TEXT("ChaosVehiclesPlugin is not enabled in this project, so there is no wheeled vehicle movement to read."));
        return true;
    }
    McpVehicle::FCar Car;
    Car.Model.Wheels.SetNum(4);
    Car.Movement = NewObject<UActorComponent>(GetTransientPackage(), Wheeled);
    TArray<TSharedPtr<FJsonValue>> Rows;
    FString Why;
    TestFalse(TEXT("a car whose physics vehicle Chaos never created has no wheel states to read"), McpVehicle::ReadWheelStates(Car, true, Rows, Why));
    TestEqual(TEXT("no wheel state is read"), Rows.Num(), 0);
    TestFalse(TEXT("no spring load is taken as measured"), Car.bMeasuredLoads);
    TestTrue(TEXT("the reason counts the states Chaos holds against the car's wheels"), Why.Contains(TEXT("Chaos holds 0 wheel states for the car's 4 wheels")));
    return true;
}

namespace
{
double GraphPeak(const McpVehicle::FWheel& W)
{
    double Peak = W.Graph.Y[0];
    for (const double Y : W.Graph.Y)
    {
        Peak = FMath::Max(Peak, Y);
    }
    return Peak;
}

double GraphSlope(const McpVehicle::FWheel& W)
{
    return (W.Graph.Y[1] - W.Graph.Y[0]) / (W.Graph.X[1] - W.Graph.X[0]);
}
} // namespace

bool FMcpVehicleGraphTuningTest::RunTest(const FString& Parameters)
{
    using namespace McpVehicle;
    FCar Car;
    Car.Model.Wheels.SetNum(2);
    Car.Model.Wheels[1].Axle = 1;
    for (FWheel& W : Car.Model.Wheels)
    {
        W.Graph.X = ChaosSamplePoints(20.0);
        for (const double Deg : W.Graph.X)
        {
            W.Graph.Y.Add(Deg <= 8.0 ? 3000.0 * FMath::Sin(Deg / 8.0 * UE_DOUBLE_HALF_PI) : 3000.0 - 600.0 * (Deg - 8.0) / 12.0);
        }
    }
    const double Peak = GraphPeak(Car.Model.Wheels[0]), Slope = GraphSlope(Car.Model.Wheels[0]);
    FTuning Balance;
    Balance.FrontStiffness = 0.8, Balance.RearStiffness = 1.2;
    const FCar Stiff = Tuned(Car, Balance);
    TestEqual(TEXT("the front graph's slope at no slip moves with its stiffness scale"), GraphSlope(Stiff.Model.Wheels[0]), 0.8 * Slope, 1e-6 * Slope);
    TestEqual(TEXT("the front graph's peak does not move with its stiffness scale"), GraphPeak(Stiff.Model.Wheels[0]), Peak, 1e-6 * Peak);
    TestEqual(TEXT("the rear graph's peak does not move with its stiffness scale"), GraphPeak(Stiff.Model.Wheels[1]), Peak, 0.01 * Peak);
    FTuning Grip;
    Grip.FrontFriction = 1.3, Grip.RearFriction = 0.7;
    const FCar Gripped = Tuned(Car, Grip);
    TestEqual(TEXT("the front graph's peak moves with its friction scale"), GraphPeak(Gripped.Model.Wheels[0]), 1.3 * Peak, 0.01 * Peak);
    TestEqual(TEXT("the front graph's slope at no slip does not move with its friction scale"), GraphSlope(Gripped.Model.Wheels[0]), Slope, 1e-6 * Slope);
    TestEqual(TEXT("the rear graph's peak moves with its friction scale"), GraphPeak(Gripped.Model.Wheels[1]), 0.7 * Peak, 0.01 * Peak);
    FTuning Both = Grip;
    Both.FrontStiffness = 0.8, Both.RearStiffness = 1.2;
    const FCar Written = Tuned(Car, Both);
    for (int32 I = 0; I < 2; ++I)
    {
        const double Scale = I == 0 ? 0.8 : 1.2;
        for (const double Deg : {0.5, 3.0, 7.0, 12.0, 25.0})
        {
            const double Slip = FMath::DegreesToRadians(Deg);
            const double Modelled = SlipForce(Gripped.Model.Wheels[I], Slip, Scale), Wrote = SlipForce(Written.Model.Wheels[I], Slip);
            TestTrue(FString::Printf(TEXT("wheel %d at %g deg: the tuning's model of its stiffness scale (%.6g) is the graph written (%.6g)"), I, Deg, Modelled, Wrote),
                     FMath::Abs(Modelled - Wrote) <= 1e-6 * Peak);
        }
    }
    return true;
}
#endif
