// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics compile_vehicle: a placed Chaos wheeled vehicle tuned to an understeer gradient at a speed and a
// grip limit the front axle reaches first (McpVehicleTune.h). Each tuned wheel gets a child Blueprint of its own class
// (McpVehicleWheels.cpp), made once and reused, and the vehicle's wheel setups are pointed at them. With tyre (or
// frontTyre, rearTyre) each axle's wheels first get a Magic Formula's graph (McpVehicleFit.h), and the tuning moves it.
// Everything is settled before the first write: where every wheel Blueprint goes and, with keepPlayTest, which driver
// and driver Blueprint (each car's driver has its own: McpVehicleDrive.cpp). The Blueprints are then made and saved,
// and the car's change is one undo step after them, taken back if it fails, so the car is all tuned or left as it was;
// a failure says which Blueprints were written. The tuned car is read back from what was written and judged by
// audit_vehicle's rules off the game thread, with the spin proof when proveKmh is given.

#include "Vehicle/McpVehicleAudit.h"
#include "Vehicle/McpVehicleDriver.h"
#include "Vehicle/McpVehicleFit.h"
#include "Vehicle/McpVehicleTune.h"

#include "McpPhysicsDirector.h"
#include "McpPhysicsLatent.h"

#include "Components/ActorComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPBehaviour.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "GameFramework/Actor.h"
#include "Misc/Optional.h"
#include "UObject/Package.h"

namespace McpVehicle
{
namespace
{
bool ReadPlaced(AActor& Actor, const TSharedPtr<FJsonObject>& Payload, FCar& Car, bool& bAsync, FString& Why, FString& Code)
{
    if (!ReadCar(Actor, PhysicsStep(GetJsonNumberField(Payload, TEXT("physicsFps"), 60.0), bAsync), 1.0, Car, Why, Code))
    {
        return false;
    }
    Car.Model.Surface = Payload->HasTypedField<EJson::Number>(TEXT("surfaceFriction")) ? GetJsonNumberField(Payload, TEXT("surfaceFriction"), 1.0) : GroundFriction(Actor, Car);
    // the springs' forces at rest as audit_vehicle measured them in Play (car.staticLoadsN), in place of statics
    const TArray<TSharedPtr<FJsonValue>>* Loads = nullptr;
    if (Payload->TryGetArrayField(TEXT("staticLoadsN"), Loads) && Loads->Num() != Car.Model.Wheels.Num())
    {
        Why = FString::Printf(TEXT("staticLoadsN lists %d loads, and %s has %d wheels: one load per wheel, in wheel order."), Loads->Num(), *Actor.GetActorLabel(), Car.Model.Wheels.Num());
        Code = TEXT("INVALID_ARGUMENT");
        return false;
    }
    if (Loads)
    {
        for (int32 I = 0; I < Loads->Num(); ++I)
        {
            Car.Model.Wheels[I].Static = FMath::Max(0.0, (*Loads)[I]->AsNumber()) * 100.0;
        }
        Car.bMeasuredLoads = true;
    }
    return true;
}
/** A wheel's lateral force per radian of slip at no slip, as Chaos makes it: its cornering stiffness, or its graph's
 *  first segment (Chaos interpolates the graph's samples linearly). */
double SlopeAtNoSlip(const FWheel& W)
{
    return W.Graph.IsEmpty() ? W.Stiffness : W.Graph.X.Num() > 1 && W.Graph.X[1] > W.Graph.X[0] ? (W.Graph.Y[1] - W.Graph.Y[0]) / FMath::DegreesToRadians(W.Graph.X[1] - W.Graph.X[0]) : 0.0;
}

/** An axle's factor on what the car had: its wheels' slope at no slip (or friction) as planned over as read. */
double AxleFactor(const FCar& Had, const FCar& Planned, int32 Axle, bool bFriction)
{
    double Was = 0.0, Now = 0.0;
    for (int32 I = 0; I < Had.Model.Wheels.Num() && I < Planned.Model.Wheels.Num(); ++I)
    {
        if (Had.Model.Wheels[I].Axle == Axle)
        {
            Was += bFriction ? Had.Model.Wheels[I].Friction : SlopeAtNoSlip(Had.Model.Wheels[I]);
            Now += bFriction ? Planned.Model.Wheels[I].Friction : SlopeAtNoSlip(Planned.Model.Wheels[I]);
        }
    }
    return Was > 0.0 ? Now / Was : 1.0;
}

/** The tuning's own numbers for the report, its scales each axle's factor on what the car had (the tuning itself is
 *  on the wheels the tuned ones came from, TunedFrom). */
TSharedPtr<FJsonObject> TuningRow(const FTuning& Tuning, const FCar& Had, const FCar& Planned)
{
    const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("frontStiffnessScale"), McpFindings::Round(AxleFactor(Had, Planned, 0, false), 1e-4));
    Row->SetNumberField(TEXT("rearStiffnessScale"), McpFindings::Round(AxleFactor(Had, Planned, 1, false), 1e-4));
    Row->SetNumberField(TEXT("frontFrictionScale"), McpFindings::Round(AxleFactor(Had, Planned, 0, true), 1e-4));
    Row->SetNumberField(TEXT("rearFrictionScale"), McpFindings::Round(AxleFactor(Had, Planned, 1, true), 1e-4));
    Row->SetNumberField(TEXT("frontLimitG"), McpFindings::Round(Tuning.FrontLimitG, 1e-3));
    Row->SetNumberField(TEXT("rearLimitG"), McpFindings::Round(Tuning.RearLimitG, 1e-3));
    Row->SetNumberField(TEXT("iterations"), Tuning.Iterations);
    Row->SetNumberField(TEXT("frictionPasses"), Tuning.Passes);
    return Row;
}

/** The spin proof and the speeds compile_vehicle judges the written car at. */
FAuditOptions CompileOptions(const TSharedPtr<FJsonObject>& Payload, const FTuneTargets& Targets, bool bAsync)
{
    FAuditOptions Options;
    Options.bAsyncPhysics = bAsync;
    Options.SpeedsKmh = {Targets.Speed * 0.036};
    Options.ProveKmh = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("proveKmh"), 0.0));
    Options.ProofSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("proofSeconds"), 300.0), 1.0, 3600.0);
    Options.SteerMax = FMath::Clamp(GetJsonNumberField(Payload, TEXT("steerMax"), 1.0), 0.01, 1.0);
    Options.SideSlipMaxDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("sideSlipMaxDeg"), Options.SideSlipMaxDeg), 0.5, 60.0);
    return Options;
}

/** "Written before it: a, b." or "No Blueprint was written." */
FString WrittenSentence(const TArray<TSharedPtr<FJsonValue>>& Written)
{
    TArray<FString> Paths;
    for (const TSharedPtr<FJsonValue>& Each : Written)
    {
        Paths.Add(Each->AsString());
    }
    return Paths.IsEmpty() ? FString(TEXT("No Blueprint was written.")) : FString::Printf(TEXT("Written and saved before it: %s."), *FString::Join(Paths, TEXT(", ")));
}
} // namespace

bool HandleCompileVehicle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    if (!World || McpHandlerUtils::IsPlaySessionRunning() || Name.IsEmpty() || !Payload->HasTypedField<EJson::Number>(TEXT("understeerDegPerG")))
    {
        Bridge.SendAutomationError(Socket, RequestId, !World ? TEXT("No editor world.") : McpHandlerUtils::IsPlaySessionRunning() ? TEXT("compile_vehicle writes wheel Blueprints: stop Play first.") : TEXT("actorName and understeerDegPerG are needed."),
                                   !World ? TEXT("EDITOR_NOT_READY") : McpHandlerUtils::IsPlaySessionRunning() ? TEXT("PIE_ACTIVE") : TEXT("INVALID_ARGUMENT"));
        return true;
    }
    AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
    FCar Car;
    bool bAsync = false;
    FString Why, Code;
    if (!Actor || !ReadPlaced(*Actor, Payload, Car, bAsync, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Actor ? Why : FString::Printf(TEXT("No actor %s in the level."), *Name), Actor ? Code : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FTuneTargets Targets;
    Targets.Speed = FMath::Max(1.0, GetJsonNumberField(Payload, TEXT("speedKmh"), 80.0)) * 100000.0 / 3600.0;
    Targets.UndersteerDegPerG = GetJsonNumberField(Payload, TEXT("understeerDegPerG"), 1.0);
    Targets.LimitG = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("limitG"), 0.0));
    Targets.RearMargin = FMath::Clamp(GetJsonNumberField(Payload, TEXT("rearMarginPct"), 10.0), 0.0, 100.0) / 100.0;
    // tuned from the wheels the car's tuned ones came from, on the tyres it has: compiled again to the same target, the
    // same wheels
    const FCar Had = Car;
    Car = TunedFrom(Had);
    TSharedPtr<FJsonObject> Tyres;
    if (!ApplyTyres(Payload, Car, Tyres, Why))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    KeepLimits(Had, Car, Tyres, Targets);
    FTuning Tuning = TuneCar(Car, Targets);
    if (!Tuning.bOk)
    {
        Bridge.SendAutomationError(Socket, RequestId, Tuning.Why, TEXT("NO_TUNING"));
        return true;
    }
    // everything a write could be refused for is settled first: the driver, and where every wheel Blueprint goes
    const bool bKeep = GetJsonBoolField(Payload, TEXT("keepPlayTest"), false);
    FDriverPlace DriverPlace;
    FCar Planned = Tuned(Car, Tuning);
    TArray<FTunedWheelPlace> Places;
    if ((bKeep && !PlanDriver(*World, Payload, *Actor, DriverPlace, Why, Code)) || !PlanTunedWheels(Payload, Car, Tuning, Planned, Places, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why + TEXT(" Nothing was written: the car was left as it was."), Code);
        return true;
    }
    // the limits as written: each wheel's friction to the precision its class name holds
    AxleLimits(ModelAt(Planned, Targets.Speed), Tuning.FrontLimitG, Tuning.RearLimitG);
    // the Blueprints, made and saved before the car's undo step opens
    const TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Written, Wheels;
    TArray<UClass*> Classes;
    TOptional<McpPhysicsDirector::FRecipeBefore> DriverBefore;
    auto Refuse = [&](const FString& What, const FString& WhatCode) {
        // a driver Blueprint authored again is put back, so a driver placed before keeps running what it ran
        const FString Back = DriverBefore.IsSet() ? DriverBefore.GetValue().PutBack() : FString();
        Report->SetArrayField(TEXT("writtenBlueprints"), Written);
        Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("%s The car was left as it was. %s%s"), *What, *WrittenSentence(Written), *Back), Report, WhatCode);
        return true;
    };
    for (int32 I = 0; I < Places.Num(); ++I)
    {
        const FWheel& W = Planned.Model.Wheels[I];
        bool bMade = false, bSaved = false;
        UClass* Class = TunedWheel(Places[I], W, bMade, bSaved, Why, Code);
        if (!Class)
        {
            return Refuse(Why, Code);
        }
        Classes.Add(Class);
        if (bSaved)
        {
            Written.Add(MakeShared<FJsonValueString>(Places[I].PackagePath));
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("bone"), W.Bone.ToString());
        Row->SetStringField(TEXT("wheelClass"), Class->GetPathName());
        Row->SetBoolField(TEXT("wheelClassCreated"), bMade);
        Row->SetBoolField(TEXT("wheelClassUnsaved"), Class->GetOutermost()->IsDirty());
        Row->SetNumberField(TEXT("corneringStiffness"), W.Stiffness * 1e-4);
        Row->SetNumberField(TEXT("frictionForceMultiplier"), W.Friction);
        Row->SetBoolField(TEXT("lateralSlipGraph"), !W.Graph.IsEmpty());
        if (!W.Graph.IsEmpty())
        {
            Row->SetNumberField(TEXT("graphMaxDeg"), McpFindings::Round(W.Graph.X.Last(), 1e-4));
        }
        Wheels.Add(MakeShared<FJsonValueObject>(Row));
    }
    FDrive Drive;
    UBlueprint* DriverBlueprint = nullptr;
    if (bKeep)
    {
        // the schedule from the car as it is being written (its wheels hold exactly what their classes' names say)
        Drive = DriveSchedule(Payload, Planned, Targets.Speed, FMath::Abs(World->GetGravityZ()));
        DriverBlueprint = McpPhysicsDirector::ActorBlueprint(DriverPlace.Plan.Path, true, TEXT("vehicle driver"), Why, Code);
        if (!DriverBlueprint)
        {
            return Refuse(Why, Code);
        }
        DriverBefore.Emplace(DriverBlueprint);
        const McpBlueprintBehaviour::FAuthorResult Authored =
            McpBlueprintBehaviour::Author(Bridge, RequestId, Socket, DriverBlueprint->GetPathName(), DriverRecipe(Drive), DriverBefore.GetValue().Snapshot());
        if (!McpPhysicsDirector::AuthoredAndSaved(Authored, *DriverBlueprint, Why, Code))
        {
            // Author takes its own failure back in the open Blueprint, but a replaced recipe is only on disk: Refuse puts it back
            return Refuse(Why, Code);
        }
        Written.Add(MakeShared<FJsonValueString>(DriverBlueprint->GetOutermost()->GetName()));
    }
    Report->SetObjectField(TEXT("tuning"), TuningRow(Tuning, Had, Planned));
    if (Tyres.IsValid())
    {
        Report->SetObjectField(TEXT("tyres"), Tyres);
    }
    Report->SetArrayField(TEXT("wheels"), Wheels);
    Report->SetArrayField(TEXT("writtenBlueprints"), Written);
    Report->SetStringField(TEXT("actor"), Actor->GetActorLabel());
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Vehicle")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    Actor->Modify();
    Car.Movement->Modify();
    for (int32 I = 0; I < Classes.Num(); ++I)
    {
        SetWheelClass(*Car.Movement, I, Classes[I]);
    }
    Car.Movement->PostEditChange();
    // judged on what was written: the car read back from its new wheel classes
    FCar Read;
    if (!ReadPlaced(*Actor, Payload, Read, bAsync, Why, Code))
    {
        Transaction.TakeBack();
        return Refuse(FString::Printf(TEXT("The car does not read back on its tuned wheels: %s"), *Why), TEXT("READBACK_FAILED"));
    }
    AActor* Driver = bKeep ? PlaceDriver(DriverPlace, DriverBlueprint->GeneratedClass, *Actor, Drive) : nullptr;
    if (bKeep && !Driver)
    {
        Transaction.TakeBack();
        return Refuse(TEXT("The driver could not be placed in the level."), TEXT("SPAWN_FAILED"));
    }
    const TArray<FString> Facts = Driver ? DriveFacts(Payload, Read, Drive, Driver->GetActorLabel(), DriverBlueprint->GetPathName(), *Report) : TArray<FString>();
    Transaction.DescribeInto(Report);
    FCar Plain = Read;
    Plain.Movement = nullptr; // the proof runs off the game thread on plain data
    const FAuditOptions Options = CompileOptions(Payload, Targets, bAsync);
    // the car and its driver by class and name too: a Blueprint compile while the proof runs (the car's, or the driver's
    // by another compile) replaces the placed actors, and the reply finds them again, in this level only
    const McpPhysicsDirector::FPlacedAgain CarNow(Actor), DriverNow(Driver);
    const double Hold = Drive.StartSeconds + Drive.Steer.Num() * Drive.StepSeconds + 0.5;
    const FString Message = FString::Printf(TEXT("Vehicle compiled: %s tuned to %g deg/g at %.0f km/h"), *Actor->GetActorLabel(), Targets.UndersteerDegPerG, Targets.Speed * 0.036);
    McpPhysicsLatent::Run<TSharedPtr<FJsonObject>>(Bridge, RequestId, TEXT("animation_physics compile_vehicle"), [Plain, Options]() { return AuditCar(Plain, Options); },
        [Socket, RequestId, Payload, Report, Facts, CarNow, DriverNow, bKeep, Hold, Message](UEngineWireSubsystem& Self, TSharedPtr<FJsonObject>& Proof) {
            UWorld* Now = McpHandlerUtils::GetEditorWorld();
            if (!CarNow.Find(Now) || (bKeep && !DriverNow.Find(Now)))
            {
                Self.SendAutomationResponse(Socket, RequestId, false, TEXT("The car was tuned, but it or its driver left the level, or another level was opened, before the proof finished: compile again."),
                                            Report, TEXT("ACTOR_NOT_FOUND"));
                return;
            }
            Report->SetObjectField(TEXT("proof"), Proof);
            Report->SetStringField(TEXT("verdict"), GetJsonStringField(Proof, TEXT("verdict")));
            if (bKeep)
            {
                McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_vehicle"), Facts, Hold);
            }
            Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%s; proof %s."), *Message, *GetJsonStringField(Proof, TEXT("verdict"))), Report);
        });
    return true;
}
} // namespace McpVehicle
