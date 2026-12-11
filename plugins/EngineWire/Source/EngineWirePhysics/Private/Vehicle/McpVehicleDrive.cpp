// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's keepPlayTest (McpVehicleDriver.h): the driver placed for the car, and a Play test that the handling
// curve the model predicts (each held input's steady lateral acceleration and yaw rate) is what the game shows.

#include "Vehicle/McpVehicleDriver.h"

#include "McpPhysicsDirector.h"
#include "Vehicle/McpVehicleAudit.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "GameFramework/Actor.h"

namespace McpVehicle
{
namespace
{
void SetDriverNumber(AActor& Driver, const TCHAR* Var, double Value)
{
    if (const FDoubleProperty* Slot = CastField<FDoubleProperty>(Driver.GetClass()->FindPropertyByName(Var)))
    {
        Slot->SetPropertyValue_InContainer(&Driver, Value);
    }
}

void SetDriverObject(AActor& Driver, const TCHAR* Var, UObject* Value)
{
    if (const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Driver.GetClass()->FindPropertyByName(Var)))
    {
        Slot->SetObjectPropertyValue_InContainer(&Driver, Value);
    }
}

void SetDriverSteer(AActor& Driver, const TArray<double>& Steer)
{
    const FArrayProperty* Slot = CastField<FArrayProperty>(Driver.GetClass()->FindPropertyByName(DriverVars::Steer));
    const FDoubleProperty* Item = Slot ? CastField<FDoubleProperty>(Slot->Inner) : nullptr;
    if (!Item)
    {
        return;
    }
    FScriptArrayHelper Values(Slot, Slot->ContainerPtrToValuePtr<void>(&Driver));
    Values.Resize(Steer.Num());
    for (int32 I = 0; I < Steer.Num(); ++I)
    {
        Item->SetPropertyValue(Values.GetRawPtr(I), Steer[I]);
    }
}

/** The steady turn at Speed for each held input, on Car at the Play test's step. */
struct FPoint
{
    double Input = 0.0, AyG = 0.0, YawDeg = 0.0, SideSlipDeg = 0.0;
    bool bFound = false;
};
TArray<FPoint> Predict(const FCar& Car, double Speed, const TArray<double>& Inputs)
{
    TArray<FPoint> Out;
    const FVehicle V = ModelAt(Car, Speed);
    for (const double Input : Inputs)
    {
        TArray<double> Delta;
        SteerAt(Car, Speed, Input, Delta);
        const FSteady Turn = SteadyTurn(V, Speed, Delta);
        FPoint P;
        P.Input = Input, P.bFound = Turn.bFound, P.AyG = Turn.AyG, P.YawDeg = FMath::RadiansToDegrees(Turn.Yaw), P.SideSlipDeg = Turn.SideSlipDeg;
        Out.Add(P);
    }
    return Out;
}
} // namespace

bool KeepDriveTest(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
                   AActor& Car, const FCar& Written, double Speed, FJsonObject& Report, FString& Why, FString& Code)
{
    if (!GetJsonBoolField(Payload, TEXT("keepPlayTest"), false))
    {
        return true;
    }
    UWorld* World = Car.GetWorld();
    UPrimitiveComponent* Body = Cast<UPrimitiveComponent>(Car.GetRootComponent());
    if (!World || !Body || !Written.Movement)
    {
        Why = TEXT("the car has no simulating root body or movement component to drive"), Code = TEXT("NOT_A_VEHICLE");
        return false;
    }
    // the prediction at the step the Play test runs Chaos at
    FCar Played = Written;
    bool bAsync = false;
    Played.Model.Dt = PhysicsStep(McpPlayTests::SteppedFps(McpPlayTests::FSpec()), bAsync);
    FDrive Drive;
    Drive.Speed = Speed;
    Drive.Gravity = FMath::Abs(World->GetGravityZ());
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (Payload->TryGetArrayField(TEXT("playTestSteer"), Given) && Given->Num() > 0)
    {
        for (const TSharedPtr<FJsonValue>& Each : *Given)
        {
            Drive.Steer.Add(FMath::Clamp(Each->AsNumber(), -1.0, 1.0));
        }
    }
    else
    {
        // along the handling curve up to most of the grip: a quarter, a half and three quarters of the limit's input
        const FLimit Limit = LimitAt(Played, Speed);
        const double Top = FMath::Abs(Limit.AtInput) > 0.0 ? FMath::Abs(Limit.AtInput) : 1.0;
        Drive.Steer = {0.25 * Top, 0.5 * Top, 0.75 * Top};
    }
    const TArray<FPoint> Points = Predict(Played, Speed, Drive.Steer);
    UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(GetJsonStringField(Payload, TEXT("driverBlueprintPath"), TEXT("/Game/Vehicles/BP_VehicleDriver")), true, TEXT("vehicle driver"), Why, Code);
    if (!Blueprint)
    {
        return false;
    }
    const McpBlueprintBehaviour::FAuthorResult Authored = McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, Blueprint->GetPathName(), DriverRecipe(Drive));
    if (!Authored.bApplied)
    {
        Why = Authored.Message, Code = Authored.ErrorCode;
        return false;
    }
    const FString Name = GetJsonStringField(Payload, TEXT("driverName"), Car.GetActorLabel() + TEXT("_Driver"));
    AActor* Driver = McpPhysicsDirector::Placed(*World, Blueprint->GeneratedClass, Name);
    Driver = Driver ? Driver : SpawnActorInEditorWorld<AActor>(Blueprint->GeneratedClass, Car.GetActorLocation(), FRotator::ZeroRotator, Name);
    if (!Driver)
    {
        Why = TEXT("the driver Blueprint was written, but it could not be placed in the level"), Code = TEXT("SPAWN_FAILED");
        return false;
    }
    Driver->Modify();
    SetDriverObject(*Driver, DriverVars::Car, &Car);
    SetDriverObject(*Driver, DriverVars::Body, Body);
    SetDriverObject(*Driver, DriverVars::Movement, Written.Movement);
    SetDriverNumber(*Driver, DriverVars::Speed, Drive.Speed);
    SetDriverNumber(*Driver, DriverVars::StartSeconds, Drive.StartSeconds);
    SetDriverNumber(*Driver, DriverVars::StepSeconds, Drive.StepSeconds);
    SetDriverNumber(*Driver, DriverVars::Gravity, Drive.Gravity);
    SetDriverSteer(*Driver, Drive.Steer);
    Driver->MarkPackageDirty();
    // each step judged after it settles: the measured u r / g and yaw rate within the tolerance of the steady turn
    const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestTolerancePct"), 10.0), 1.0, 100.0) / 100.0;
    const FString Label = Driver->GetActorLabel();
    TArray<FString> Facts;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 I = 0; I < Points.Num(); ++I)
    {
        const FPoint& P = Points[I];
        const double From = Drive.StartSeconds + I * Drive.StepSeconds + Drive.SettleSeconds, To = Drive.StartSeconds + (I + 1) * Drive.StepSeconds;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("input"), McpFindings::Round(P.Input, 1e-4));
        Row->SetBoolField(TEXT("steady"), P.bFound);
        Row->SetNumberField(TEXT("lateralG"), McpFindings::Round(P.AyG, 1e-4));
        Row->SetNumberField(TEXT("yawRateDegS"), McpFindings::Round(P.YawDeg, 1e-3));
        Row->SetNumberField(TEXT("sideSlipDeg"), McpFindings::Round(P.SideSlipDeg, 1e-3));
        Row->SetNumberField(TEXT("fromSeconds"), From);
        Row->SetNumberField(TEXT("toSeconds"), To);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        if (P.bFound)
        {
            const FString Named = McpPlayTests::AssertionName(Label);
            Facts.Add(FString::Printf(TEXT("during %g..%g: (abs(%s.%s - %.5f) <= %.5f and abs(%s.%s - %.4f) <= %.4f)"), From, To, *Named, DriverVars::LateralG, P.AyG,
                                      FMath::Max(0.02, Tolerance * FMath::Abs(P.AyG)), *Named, DriverVars::YawRate, P.YawDeg, FMath::Max(0.5, Tolerance * FMath::Abs(P.YawDeg))));
        }
    }
    const TSharedPtr<FJsonObject> Plan = MakeShared<FJsonObject>();
    Plan->SetStringField(TEXT("driver"), Label);
    Plan->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
    Plan->SetNumberField(TEXT("speedKmh"), McpFindings::Round(Speed * 0.036, 1e-2));
    Plan->SetNumberField(TEXT("physicsStepSeconds"), McpFindings::Round(Played.Model.Dt, 1e-6));
    Plan->SetArrayField(TEXT("steps"), Rows);
    Report.SetObjectField(TEXT("drive"), Plan);
    McpPlayTests::KeepCompiledInto(Report, Payload, TEXT("animation_physics.compile_vehicle"), Facts, Drive.StartSeconds + Points.Num() * Drive.StepSeconds + 0.5);
    return true;
}
} // namespace McpVehicle
