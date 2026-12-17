// Copyright (c) 2025 EngineWire Contributors
//
// audit_vehicle's wheel-state guard (McpVehicleAudit.h, ReadWheelStates): Chaos's GetWheelState indexes its wheel states
// unchecked, and Chaos holds none until it creates the car's physics vehicle in a game world. A wheeled movement
// component that never did (made here outside any world, as a car Chaos refused is in Play) is read without a single
// GetWheelState call: nothing measured, no load taken, and the reason counts the states held against the car's wheels.

#include "Vehicle/McpVehicleAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleWheelStatesTest, "EngineWire.Physics.Vehicle.WheelStates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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

#endif
