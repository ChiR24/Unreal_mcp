// Copyright (c) 2025 EngineWire Contributors
//
// audit_vehicle's wheel-state guard (McpVehicleAudit.h, ReadWheelStates): Chaos's GetWheelState indexes its wheel states
// unchecked, and Chaos holds none until it creates the car's physics vehicle in a game world. A wheeled movement
// component that never did (made here outside any world, as a car Chaos refused is in Play) is read without a single
// GetWheelState call: nothing measured, no load taken, and the reason counts the states held against the car's wheels.
//
// compile_vehicle's tuning of a LateralSlipGraph read off a wheel (McpVehicleTune.h, Tuned): the stiffness scale moves
// the graph's slope at no slip and not its peak's force, and the friction scale its peak and not its slope. The graph
// rises to 3000 at 8 degrees and falls to 2400 at 20, sampled where Chaos samples it; the peaks are met to Chaos's
// sampling (1 % here), the stretched slope exactly where the stretch stays on the first segment. The tuning's own model
// of a stiffness scale on the friction-tuned graph (SlipForce with a scale) is the graph that is written, to rounding.
// A softer front stretches the peak along the slip axis: a graph whose last key is at 10 degrees, softened to 0.6,
// loses its peak cut off at its own range (7.6 % here), and keeps it to Chaos's sampling (0.5 %) over the range the
// tuning's span stretches it to, keyed where Chaos's own float steps land.
//
// The driver's recipe (McpVehicleDriver.h) reads the car's body and wheeled movement from DriveCar when Play begins,
// never holding them in the editor (a Blueprint car's construction script makes its components anew whenever it reruns):
// BeginPlay, and nothing else, sets DriveBody from the car's root cast to a primitive and DriveMovement from the car's
// ChaosWheeledVehicleMovementComponent, and neither is a variable a placed driver keeps a value of its own for.

#include "Vehicle/McpVehicleAudit.h"
#include "Vehicle/McpVehicleDriver.h"
#include "Vehicle/McpVehicleTune.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/ActorComponent.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleWheelStatesTest, "EngineWire.Physics.Vehicle.WheelStates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleGraphTuningTest, "EngineWire.Physics.Vehicle.GraphTuning", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVehicleDriverReadsCarTest, "EngineWire.Physics.Vehicle.DriverReadsCar", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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

/** A front wheel whose graph peaks at 3000 at 8 degrees and falls to 2400 at its last key, 10 degrees. */
McpVehicle::FCar ShortGraphCar()
{
    McpVehicle::FCar Car;
    Car.Model.Wheels.SetNum(1);
    McpVehicle::FWheel& W = Car.Model.Wheels[0];
    W.Graph.X = McpVehicle::ChaosSamplePoints(10.0);
    for (const double Deg : W.Graph.X)
    {
        W.Graph.Y.Add(Deg <= 8.0 ? 3000.0 * FMath::Sin(Deg / 8.0 * UE_DOUBLE_HALF_PI) : 3000.0 - 300.0 * (Deg - 8.0));
    }
    return Car;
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
    const FCar Short = ShortGraphCar();
    const double ShortPeak = GraphPeak(Short.Model.Wheels[0]);
    FTuning Soft;
    Soft.FrontStiffness = 0.6;
    TestTrue(TEXT("softened and cut off at its own last key, the graph loses its peak"), GraphPeak(Tuned(Short, Soft).Model.Wheels[0]) < 0.95 * ShortPeak);
    Soft.FrontSpan = 1.0 / 0.6;
    const FWheel Kept = Tuned(Short, Soft).Model.Wheels[0];
    TestTrue(TEXT("sampled over its range stretched by the span"), Kept.Graph.X.Last() >= 10.0 / 0.6);
    TestTrue(TEXT("keyed where Chaos samples a curve whose last key is there"), ChaosSamplePoints(Kept.Graph.X.Last()) == Kept.Graph.X);
    TestEqual(TEXT("the peak kept, to Chaos's sampling"), GraphPeak(Kept), ShortPeak, 0.005 * ShortPeak);
    const double ShortSlope = GraphSlope(Short.Model.Wheels[0]);
    TestEqual(TEXT("its slope at no slip the stiffness scale's, to the read graph's segments"), GraphSlope(Kept), 0.6 * ShortSlope, 1e-3 * ShortSlope);
    return true;
}

namespace
{
/** A recipe's event graph: its nodes by id and its links, "$id.Pin" to "$id.Pin". */
struct FRecipeGraph
{
    TMap<FString, TSharedPtr<FJsonObject>> Nodes;
    TArray<TPair<FString, FString>> Links;

    explicit FRecipeGraph(const FJsonObject& Recipe)
    {
        for (const TSharedPtr<FJsonValue>& Each : Recipe.GetArrayField(TEXT("eventGraph")))
        {
            const TSharedPtr<FJsonObject> Step = Each->AsObject();
            if (Step->GetStringField(TEXT("edit")) == TEXT("create_node"))
            {
                Nodes.Add(Step->GetStringField(TEXT("id")), Step);
            }
            else
            {
                Links.Emplace(Step->GetStringField(TEXT("from")), Step->GetStringField(TEXT("to")));
            }
        }
    }
    static FString NodeOf(const FString& Pin)
    {
        FString Id, Name;
        return Pin.Mid(1).Split(TEXT("."), &Id, &Name) ? Id : FString();
    }
    /** The ids of the nodes of Type on Member (a variable's or a function's name). */
    TArray<FString> Of(const TCHAR* Type, const TCHAR* Member) const
    {
        TArray<FString> Out;
        for (const TPair<FString, TSharedPtr<FJsonObject>>& Each : Nodes)
        {
            FString Named;
            if (Each.Value->GetStringField(TEXT("nodeType")) == Type && Each.Value->TryGetStringField(TEXT("memberName"), Named) && Named == Member)
            {
                Out.Add(Each.Key);
            }
        }
        return Out;
    }
    /** The output, "$id.Pin", that feeds the pin To. */
    FString From(const FString& To) const
    {
        const TPair<FString, FString>* Link = Links.FindByPredicate([&To](const TPair<FString, FString>& Each) { return Each.Value == To; });
        return Link ? Link->Key : FString();
    }
    FString Field(const FString& Id, const TCHAR* Name) const
    {
        const TSharedPtr<FJsonObject>* Node = Nodes.Find(Id);
        FString Out;
        return Node && (*Node)->TryGetStringField(Name, Out) ? Out : FString();
    }
    /** The nodes an event runs: those its exec output reaches. */
    TSet<FString> RunBy(const FString& Event) const
    {
        TSet<FString> Run = {Event};
        for (bool bGrew = true; bGrew;)
        {
            bGrew = false;
            for (const TPair<FString, FString>& Each : Links)
            {
                if (Each.Value.EndsWith(TEXT(".execute")) && Run.Contains(NodeOf(Each.Key)) && !Run.Contains(NodeOf(Each.Value)))
                {
                    Run.Add(NodeOf(Each.Value));
                    bGrew = true;
                }
            }
        }
        return Run;
    }
};

bool InstanceEditable(const FJsonObject& Recipe, const TCHAR* Variable)
{
    for (const TSharedPtr<FJsonValue>& Each : Recipe.GetArrayField(TEXT("variables")))
    {
        if (Each->AsObject()->GetStringField(TEXT("variableName")) == Variable)
        {
            return Each->AsObject()->GetBoolField(TEXT("instanceEditable"));
        }
    }
    return true;
}
} // namespace

bool FMcpVehicleDriverReadsCarTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpVehicle;
    const TSharedPtr<FJsonObject> Recipe = DriverRecipe(FDrive());
    const FRecipeGraph Graph(*Recipe);
    TestFalse(TEXT("DriveBody is no value a placed driver keeps"), InstanceEditable(*Recipe, DriverVars::Body));
    TestFalse(TEXT("nor is DriveMovement"), InstanceEditable(*Recipe, DriverVars::Movement));
    TestTrue(TEXT("DriveCar is the placed driver's own"), InstanceEditable(*Recipe, DriverVars::Car));
    const TSet<FString> Begin = Graph.RunBy(TEXT("drive_begin"));
    const TArray<FString> SetBody = Graph.Of(TEXT("VariableSet"), DriverVars::Body), SetMovement = Graph.Of(TEXT("VariableSet"), DriverVars::Movement);
    if (!TestTrue(TEXT("DriveBody and DriveMovement are each set once, by BeginPlay"),
                  SetBody.Num() == 1 && SetMovement.Num() == 1 && Begin.Contains(SetBody[0]) && Begin.Contains(SetMovement[0])))
    {
        return false;
    }
    // DriveMovement: the car's wheeled movement
    const FString Movement = FRecipeGraph::NodeOf(Graph.From(FString::Printf(TEXT("$%s.%s"), *SetMovement[0], DriverVars::Movement)));
    TestEqual(TEXT("DriveMovement is the car's component"), Graph.Field(Movement, TEXT("memberName")), FString(TEXT("GetComponentByClass")));
    const TSharedPtr<FJsonObject>* Defaults = nullptr;
    const TSharedPtr<FJsonObject>* Node = Graph.Nodes.Find(Movement);
    FString Named;
    TestTrue(TEXT("of the wheeled movement's class"), Node && (*Node)->TryGetObjectField(TEXT("pinDefaults"), Defaults) && (*Defaults)->TryGetStringField(TEXT("ComponentClass"), Named) &&
                                                          Named == TEXT("/Script/ChaosVehicles.ChaosWheeledVehicleMovementComponent"));
    TestTrue(TEXT("asked of DriveCar"), Graph.From(FString::Printf(TEXT("$%s.self"), *Movement)).EndsWith(FString(TEXT(".")) + DriverVars::Car));
    // DriveBody: the car's root, cast to a primitive
    const FString ToPrimitive = FRecipeGraph::NodeOf(Graph.From(FString::Printf(TEXT("$%s.%s"), *SetBody[0], DriverVars::Body)));
    TestTrue(TEXT("DriveBody is a cast to a primitive"),
             Graph.Field(ToPrimitive, TEXT("nodeType")) == TEXT("Cast") && Graph.Field(ToPrimitive, TEXT("targetClass")) == TEXT("/Script/Engine.PrimitiveComponent"));
    const FString Root = FRecipeGraph::NodeOf(Graph.From(FString::Printf(TEXT("$%s.Object"), *ToPrimitive)));
    TestEqual(TEXT("of the root component"), Graph.Field(Root, TEXT("memberName")), FString(TEXT("K2_GetRootComponent")));
    TestTrue(TEXT("of DriveCar"), Graph.From(FString::Printf(TEXT("$%s.self"), *Root)).EndsWith(FString(TEXT(".")) + DriverVars::Car));
    return true;
}
#endif
