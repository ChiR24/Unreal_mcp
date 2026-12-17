// Copyright (c) 2025 EngineWire Contributors
//
// compile_vehicle's keepPlayTest (McpVehicleDriver.h): the driver placed for the car, and a Play test that the handling
// curve the model predicts (each held input's steady lateral acceleration and yaw rate) is what the game shows. A
// driver's schedule is written as its Blueprint's class defaults, so each car's driver has a Blueprint of its own, and
// which driver and Blueprint a compile writes is settled before anything is written.

#include "Vehicle/McpVehicleDriver.h"

#include "McpPhysicsDirector.h"
#include "Vehicle/McpVehicleAudit.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpVehicle
{
namespace
{
constexpr const TCHAR* DriverRole = TEXT("vehicle driver");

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

/** The car a driver's DriveCar variable names, if it is a driver at all. */
const AActor* DrivenBy(const AActor& Driver)
{
    const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Driver.GetClass()->FindPropertyByName(DriverVars::Car));
    return Slot ? Cast<AActor>(Slot->GetObjectPropertyValue_InContainer(&Driver)) : nullptr;
}

/** The car's model at the step the Play test runs Chaos at. */
FCar Played(const FCar& Car)
{
    FCar Out = Car;
    bool bAsync = false;
    Out.Model.Dt = PhysicsStep(McpPlayTests::SteppedFps(McpPlayTests::FSpec()), bAsync);
    return Out;
}
} // namespace

bool PlanDriver(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const AActor& Car, FDriverPlace& Out, FString& Why, FString& Code)
{
    // the drivers that drive this car now: a car takes one, since two would fight over its inputs in Play
    TArray<AActor*> Drivers;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (IsValid(*It) && DrivenBy(**It) == &Car)
        {
            Drivers.Add(*It);
        }
    }
    Out.Name = GetJsonStringField(Payload, TEXT("driverName"));
    const bool bOneSeen = Drivers.Num() == 1 && McpCapabilityPrincipal::ActiveRequestPermitsObject(Drivers[0]);
    Out.Name = !Out.Name.IsEmpty() ? Out.Name : bOneSeen ? Drivers[0]->GetActorLabel() : Car.GetActorLabel() + TEXT("_Driver");
    // the Blueprint: as given, else the one the driver of that name already runs, else one of its own
    AActor* Named = McpActorAnsweringTo(&World, Out.Name);
    const bool bNamedSeen = Named && McpCapabilityPrincipal::ActiveRequestPermitsObject(Named);
    const UBlueprint* Running = bNamedSeen && DrivenBy(*Named) ? UBlueprint::GetBlueprintFromClass(Named->GetClass()) : nullptr;
    Out.Path = GetJsonStringField(Payload, TEXT("driverBlueprintPath"));
    Out.Path = !Out.Path.IsEmpty() ? Out.Path : Running ? Running->GetPathName() : McpPhysicsDirector::OwnBlueprintPath(World, TEXT("/Game/Vehicles"), Out.Name);
    if (!McpPhysicsDirector::CanHoldActorBlueprint(Out.Path, DriverRole, Why, Code))
    {
        return false;
    }
    FString Missing, MissingCode;
    const UBlueprint* Existing = McpPhysicsDirector::ActorBlueprint(Out.Path, false, DriverRole, Missing, MissingCode);
    UClass* Class = Existing ? Existing->GeneratedClass : nullptr;
    if (Named && (!Class || !Named->IsA(Class) || !bNamedSeen))
    {
        Why = FString::Printf(TEXT("%s. For the driver, that is driverName; a placed driver keeps the Blueprint it runs."), *McpActorNameTakenMessage(Out.Name, *Named));
        Code = TEXT("ACTOR_NAME_TAKEN");
        return false;
    }
    Out.Driver = Named;
    const AActor* Other = Out.Driver ? DrivenBy(*Out.Driver) : nullptr;
    if (Other && Other != &Car)
    {
        const FString OtherCar = McpCapabilityPrincipal::ActiveRequestPermitsObject(Other) ? Other->GetActorLabel() : FString(TEXT("another car"));
        Why = FString::Printf(TEXT("%s already drives %s: keeping %s's Play test with it would take that car's driver away. Name another driver (driverName)."), *Out.Name,
                              *OtherCar, *Car.GetActorLabel());
        Code = TEXT("DIRECTOR_IN_USE");
        return false;
    }
    const AActor* Mine = Out.Driver;
    const int32 Rivals = Drivers.FilterByPredicate([Mine](const AActor* Each) { return Each != Mine; }).Num();
    if (Rivals > 0)
    {
        Why = FString::Printf(TEXT("%s already has %d driver%s other than %s: two drivers would fight over its inputs in Play. Leave driverName out to use its driver, or delete the other first."),
                              *Car.GetActorLabel(), Rivals, Rivals == 1 ? TEXT("") : TEXT("s"), *Out.Name);
        Code = TEXT("CAR_ALREADY_DRIVEN");
        return false;
    }
    return !Existing || McpPhysicsDirector::Claim(*Existing, World, [Mine](const AActor& Each) { return &Each == Mine; }, DriverRole, Why, Code);
}

FDrive DriveSchedule(const TSharedPtr<FJsonObject>& Payload, const FCar& Car, double Speed, double Gravity)
{
    FDrive Drive;
    Drive.Speed = Speed;
    Drive.Gravity = Gravity;
    const TArray<TSharedPtr<FJsonValue>>* Given = nullptr;
    if (Payload->TryGetArrayField(TEXT("playTestSteer"), Given) && Given->Num() > 0)
    {
        for (const TSharedPtr<FJsonValue>& Each : *Given)
        {
            Drive.Steer.Add(FMath::Clamp(Each->AsNumber(), -1.0, 1.0));
        }
        return Drive;
    }
    // along the handling curve up to most of the grip: a quarter, a half and three quarters of the limit's input
    const FLimit Limit = LimitAt(Played(Car), Speed);
    const double Top = FMath::Abs(Limit.AtInput) > 0.0 ? FMath::Abs(Limit.AtInput) : 1.0;
    Drive.Steer = {0.25 * Top, 0.5 * Top, 0.75 * Top};
    return Drive;
}

AActor* PlaceDriver(const FDriverPlace& Place, UClass* Class, AActor& Car, UObject* Movement, const FDrive& Drive)
{
    // found again by name: the driver Blueprint's compile replaced its placed instances, Place.Driver among them
    AActor* Driver = Place.Driver && Class && Car.GetWorld() ? McpPhysicsDirector::Placed(*Car.GetWorld(), Class, Place.Name) : nullptr;
    Driver = Driver ? Driver : Class ? SpawnActorInEditorWorld<AActor>(Class, Car.GetActorLocation(), FRotator::ZeroRotator, Place.Name) : nullptr;
    if (!Driver)
    {
        return nullptr;
    }
    Driver->Modify();
    SetDriverObject(*Driver, DriverVars::Car, &Car);
    SetDriverObject(*Driver, DriverVars::Body, Car.GetRootComponent());
    SetDriverObject(*Driver, DriverVars::Movement, Movement);
    SetDriverNumber(*Driver, DriverVars::Speed, Drive.Speed);
    SetDriverNumber(*Driver, DriverVars::StartSeconds, Drive.StartSeconds);
    SetDriverNumber(*Driver, DriverVars::StepSeconds, Drive.StepSeconds);
    SetDriverNumber(*Driver, DriverVars::Gravity, Drive.Gravity);
    SetDriverSteer(*Driver, Drive.Steer);
    Driver->MarkPackageDirty();
    return Driver;
}

TArray<FString> DriveFacts(const TSharedPtr<FJsonObject>& Payload, const FCar& Written, const FDrive& Drive, const FString& Driver, const FString& BlueprintPath, FJsonObject& Report)
{
    // each step judged after it settles: the measured u r / g and yaw rate within the tolerance of the steady turn the
    // car as written makes at the Play test's step
    const FCar Car = Played(Written);
    const FVehicle V = ModelAt(Car, Drive.Speed);
    const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("playTestTolerancePct"), 10.0), 1.0, 100.0) / 100.0;
    const FString Named = McpPlayTests::AssertionName(Driver);
    TArray<FString> Facts;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 I = 0; I < Drive.Steer.Num(); ++I)
    {
        TArray<double> Delta;
        SteerAt(Car, Drive.Speed, Drive.Steer[I], Delta);
        const FSteady Turn = SteadyTurn(V, Drive.Speed, Delta);
        const double YawDeg = FMath::RadiansToDegrees(Turn.Yaw);
        const double From = Drive.StartSeconds + I * Drive.StepSeconds + Drive.SettleSeconds, To = Drive.StartSeconds + (I + 1) * Drive.StepSeconds;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("input"), McpFindings::Round(Drive.Steer[I], 1e-4));
        Row->SetBoolField(TEXT("steady"), Turn.bFound);
        Row->SetNumberField(TEXT("lateralG"), McpFindings::Round(Turn.AyG, 1e-4));
        Row->SetNumberField(TEXT("yawRateDegS"), McpFindings::Round(YawDeg, 1e-3));
        Row->SetNumberField(TEXT("sideSlipDeg"), McpFindings::Round(Turn.SideSlipDeg, 1e-3));
        Row->SetNumberField(TEXT("fromSeconds"), From);
        Row->SetNumberField(TEXT("toSeconds"), To);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        if (Turn.bFound)
        {
            Facts.Add(FString::Printf(TEXT("during %g..%g: (abs(%s.%s - %.5f) <= %.5f and abs(%s.%s - %.4f) <= %.4f)"), From, To, *Named, DriverVars::LateralG, Turn.AyG,
                                      FMath::Max(0.02, Tolerance * FMath::Abs(Turn.AyG)), *Named, DriverVars::YawRate, YawDeg, FMath::Max(0.5, Tolerance * FMath::Abs(YawDeg))));
        }
    }
    const TSharedPtr<FJsonObject> Plan = MakeShared<FJsonObject>();
    Plan->SetStringField(TEXT("driver"), Driver);
    Plan->SetStringField(TEXT("blueprintPath"), BlueprintPath);
    Plan->SetNumberField(TEXT("speedKmh"), McpFindings::Round(Drive.Speed * 0.036, 1e-2));
    Plan->SetNumberField(TEXT("physicsStepSeconds"), McpFindings::Round(Car.Model.Dt, 1e-6));
    Plan->SetArrayField(TEXT("steps"), Rows);
    Report.SetObjectField(TEXT("drive"), Plan);
    return Facts;
}
} // namespace McpVehicle
