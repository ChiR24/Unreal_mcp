// Copyright (c) 2025 EngineWire Contributors
//
// A graph read off a wheel and tuned to what it already does (McpVehicleFit.h, KeepSameGraph) is the wheel's own graph,
// key for key, so its tag names the same wheel class; one 0.1 % off is another. Written to a Chaos wheel as a compile
// writes it, for a Magic Formula tyre to 20 degrees.

#include "Vehicle/McpVehicleFit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleSameGraphTest, "EngineWire.Physics.Vehicle.SameGraph", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpVehicleSameGraphTest::RunTest(const FString& Parameters)
{
    UClass* WheelType = FindObject<UClass>(nullptr, TEXT("/Script/ChaosVehicles.ChaosVehicleWheel"));
    if (!WheelType)
    {
        AddInfo(TEXT("ChaosVehiclesPlugin is not enabled in this project, so there is no wheel class to hold a graph."));
        return true;
    }
    UObject* Wheel = NewObject<UObject>(GetTransientPackage(), WheelType);
    McpVehicle::FWheel Tyre;
    Tyre.Resting = Tyre.Static = 3.0e5;
    McpVehicle::PutTyre(Tyre, {10.0, 1.9, 1.05, 0.97}, 20.0);
    McpVehicle::WriteGraph(*Wheel, Tyre.Graph);
    const FString Tag = McpVehicle::GraphTag(Tyre.Graph);
    const auto Nudged = [&Tyre, Wheel](double By) {
        McpVehicle::FGraph Graph = Tyre.Graph;
        for (double& Y : Graph.Y)
        {
            Y *= By;
        }
        McpVehicle::KeepSameGraph(*Wheel, Graph);
        return Graph;
    };
    McpVehicle::FGraph Off = Tyre.Graph;
    Off.Y[10] *= 1.0 + 2e-6;
    TestTrue(TEXT("a graph a rounding off the wheel's has another tag"), McpVehicle::GraphTag(Off) != Tag);
    TestEqual(TEXT("tuned to what the wheel already does, the graph is the wheel's own"), McpVehicle::GraphTag(Nudged(1.0 + 2e-6)), Tag);
    TestTrue(TEXT("and the wheel holds it exactly"), McpVehicle::HoldsGraph(*Wheel, Nudged(1.0 + 2e-6)));
    TestTrue(TEXT("a graph 0.1 % off is a new one, left as it is"), McpVehicle::GraphTag(Nudged(1.001)) != Tag && !McpVehicle::HoldsGraph(*Wheel, Nudged(1.001)));
    return true;
}
#endif
