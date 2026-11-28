// Copyright (c) 2025 EngineWire Contributors
//
// A Chaos car's steering (McpVehicleRead.h): its SteeringSetup read, and each wheel's steer by Chaos's own
// FSimpleSteeringSim (ChaosVehiclesCore).

#include "Vehicle/McpVehicleRead.h"

#include "Components/ActorComponent.h"
#include "Curves/CurveFloat.h"
#include "SteeringSystem.h"
#include "Vehicle/McpVehicleReflect.h"
#include "VehicleUtility.h"

namespace McpVehicle
{
using namespace Reflect;

// Chaos's config from SteeringSetup, its curve sampled as FVehicleSteeringConfig::FillSteeringSetup does.
void ReadSteering(const UActorComponent& Movement, const TArray<FVector>& Rest, FSteering& Out)
{
    const UScriptStruct* SteeringType = nullptr;
    const void* Steering = NestedOf(&Movement, Movement.GetClass(), TEXT("SteeringSetup"), SteeringType);
    Out.Type = static_cast<uint8>(NumberOf(Steering, SteeringType, TEXT("SteeringType"), 1.0));
    Out.AngleRatio = NumberOf(Steering, SteeringType, TEXT("AngleRatio"), 0.7);
    for (const FVector& Each : Rest)
    {
        Out.WheelBase = FMath::Max(Out.WheelBase, 2.0 * FMath::Abs(Each.X));
        Out.TrackWidth = FMath::Max(Out.TrackWidth, 2.0 * FMath::Abs(Each.Y));
    }
    if (const FRuntimeFloatCurve* Curve = StructOf<FRuntimeFloatCurve>(Steering, SteeringType, TEXT("SteeringCurve"), FRuntimeFloatCurve::StaticStruct());
        Curve && Curve->GetRichCurveConst() && Curve->GetRichCurveConst()->GetNumKeys() > 0)
    {
        const FRichCurve& Rich = *Curve->GetRichCurveConst();
        float Lowest = 0.f, Highest = 1.f;
        Rich.GetValueRange(Lowest, Highest);
        const float MaxX = Rich.GetLastKey().Time;
        for (float X = 0.f; X <= MaxX; X += MaxX / 20.f)
        {
            Out.SpeedCurve.Add(FVector2D(X, Rich.Eval(X) / Highest));
            if (MaxX <= 0.f)
            {
                break;
            }
        }
    }
}

void SteerAt(const FCar& Car, double Speed, double Input, TArray<double>& OutDelta)
{
    Chaos::FSimpleSteeringConfig Config;
    Config.SteeringType = static_cast<Chaos::ESteerType>(Car.Steering.Type);
    Config.AngleRatio = Car.Steering.AngleRatio;
    Config.TrackWidth = Car.Steering.TrackWidth, Config.WheelBase = Car.Steering.WheelBase;
    Config.SpeedVsSteeringCurve.Empty();
    for (const FVector2D& Each : Car.Steering.SpeedCurve)
    {
        Config.SpeedVsSteeringCurve.Add(Chaos::FVec2(Each.X, Each.Y));
    }
    Chaos::FSimpleSteeringSim Steering(&Config);
    const double Scale = Car.Steering.SpeedCurve.Num() > 0 ? Steering.GetSteeringFromVelocity(Chaos::CmSToMPH(Speed)) : 1.0;
    OutDelta.Reset();
    for (int32 I = 0; I < Car.Model.Wheels.Num(); ++I)
    {
        OutDelta.Add(Car.Model.Wheels[I].bSteers
            ? FMath::DegreesToRadians(Steering.GetSteeringAngle(Input * Scale, Car.MaxSteerDeg[I], Car.Side[I])) : 0.0);
    }
}
} // namespace McpVehicle
