// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_vehicle: a placed Chaos wheeled vehicle read into the handling model (McpVehicleRead.h) and
// judged by the audit's rules (McpVehicleAudit.h). The ground's friction is what Chaos would take: the physical
// material under each wheel (its trace returns the material, else the engine's default). The physics step is the
// async step where physics ticks async, else one frame at physicsFps. While Play runs with the car at rest, the
// springs' forces are measured from Chaos's own wheel states (GetWheelState) instead of taken from statics; only the
// states Chaos holds are read, since it holds none for a car whose physics vehicle it never created, and none of a car
// whose body does not simulate, whose wheels Chaos never runs (its states stay as made). The car is read on the game
// thread, and judged (with its spin proof, which can take minutes) off it.

#include "Vehicle/McpVehicleAudit.h"

#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsLatent.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "Vehicle/McpVehicleReflect.h"

namespace McpVehicle
{
namespace
{
/** How many wheel states Chaos holds for GetWheelState to read, which indexes them unchecked: GetNumWheels (their own
 *  count, sized when Chaos creates the physics vehicle in a game world), else the wheels Chaos made with them (the
 *  reflected Wheels, never more than the states); -1 when neither can be read. */
int32 WheelStateCount(UActorComponent& Movement)
{
    UFunction* Count = Movement.FindFunction(TEXT("GetNumWheels"));
    const FNumericProperty* Result = Count ? CastField<FNumericProperty>(Count->GetReturnProperty()) : nullptr;
    if (Result && Result->IsInteger() && Count->NumParms == 1)
    {
        TArray<uint8> Params;
        Params.SetNumZeroed(Count->ParmsSize);
        Movement.ProcessEvent(Count, Params.GetData());
        return static_cast<int32>(Result->GetSignedIntPropertyValue(Result->ContainerPtrToValuePtr<void>(Params.GetData())));
    }
    const FArrayProperty* Made = CastField<FArrayProperty>(Movement.GetClass()->FindPropertyByName(TEXT("Wheels")));
    return Made ? FScriptArrayHelper(Made, Made->ContainerPtrToValuePtr<void>(&Movement)).Num() : -1;
}
} // namespace

bool ReadWheelStates(FCar& Car, bool bAtRest, TArray<TSharedPtr<FJsonValue>>& Rows, FString& Why)
{
    UFunction* Get = Car.Movement ? Car.Movement->FindFunction(TEXT("GetWheelState")) : nullptr;
    const FStructProperty* Result = Get ? CastField<FStructProperty>(Get->GetReturnProperty()) : nullptr;
    const FNumericProperty* Index = Get ? CastField<FNumericProperty>(Get->FindPropertyByName(TEXT("WheelIndex"))) : nullptr;
    if (!Result || !Index)
    {
        Why = TEXT("the movement component has no GetWheelState");
        return false;
    }
    const int32 Held = WheelStateCount(*Car.Movement);
    if (Held < Car.Model.Wheels.Num())
    {
        Why = Held < 0 ? FString(TEXT("the movement component does not say how many wheel states it holds"))
                       : FString::Printf(TEXT("Chaos holds %d wheel states for the car's %d wheels: it has not created the car's physics vehicle in this Play session (Chaos makes none when a wheel setup lacks a wheel class or a bone name, or when the movement component's updated component is not a primitive component)"),
                                         Held, Car.Model.Wheels.Num());
        return false;
    }
    TArray<double> Springs;
    bool bAllContact = true;
    for (int32 I = 0; I < Car.Model.Wheels.Num(); ++I)
    {
        TArray<uint8> Params;
        Params.SetNumZeroed(Get->ParmsSize);
        for (TFieldIterator<FProperty> It(Get); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
        {
            It->InitializeValue_InContainer(Params.GetData());
        }
        Index->SetIntPropertyValue(Index->ContainerPtrToValuePtr<void>(Params.GetData()), static_cast<int64>(I));
        Car.Movement->ProcessEvent(Get, Params.GetData());
        const void* State = Result->ContainerPtrToValuePtr<void>(Params.GetData());
        auto Number = [&](const TCHAR* Name) { return Reflect::NumberOf(State, Result->Struct, Name, 0.0); };
        const bool bContact = Number(TEXT("bInContact")) != 0.0;
        bAllContact &= bContact;
        Springs.Add(Number(TEXT("SpringForce")));
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetBoolField(TEXT("inContact"), bContact);
        Row->SetNumberField(TEXT("springForceN"), McpFindings::Round(Number(TEXT("SpringForce")) * 0.01, 1e-2));
        Row->SetNumberField(TEXT("slipAngleDeg"), McpFindings::Round(FMath::RadiansToDegrees(Number(TEXT("SlipAngle"))), 1e-3));
        Row->SetBoolField(TEXT("slipping"), Number(TEXT("bIsSlipping")) != 0.0);
        Row->SetNumberField(TEXT("slipMagnitude"), McpFindings::Round(Number(TEXT("SlipMagnitude")), 1e-3));
        Row->SetBoolField(TEXT("skidding"), Number(TEXT("bIsSkidding")) != 0.0);
        Row->SetNumberField(TEXT("driveTorque"), McpFindings::Round(Number(TEXT("DriveTorque")), 1e-2));
        Row->SetNumberField(TEXT("brakeTorque"), McpFindings::Round(Number(TEXT("BrakeTorque")), 1e-2));
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        for (TFieldIterator<FProperty> It(Get); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
        {
            It->DestroyValue_InContainer(Params.GetData());
        }
    }
    if (!bAtRest)
    {
        Why = TEXT("the car is moving");
        return false;
    }
    if (!bAllContact)
    {
        Why = TEXT("a wheel is off the ground");
        return false;
    }
    for (int32 I = 0; I < Springs.Num(); ++I)
    {
        Car.Model.Wheels[I].Static = Springs[I];
    }
    Car.bMeasuredLoads = true;
    return true;
}

/** The mean friction of the physical materials under the wheels, as Chaos's suspension traces find them. */
double GroundFriction(const AActor& Car, const FCar& Read)
{
    UWorld* World = Car.GetWorld();
    const UPhysicalMaterial* Default = GEngine ? GEngine->DefaultPhysMaterial.Get() : nullptr;
    double Sum = 0.0;
    int32 Hits = 0;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(McpVehicleGround), false, &Car);
    Query.bReturnPhysicalMaterial = true;
    for (const FVector& Rest : Read.Rest)
    {
        const FVector From = Car.GetActorTransform().TransformPosition(Rest + FVector(0.0, 0.0, 50.0));
        FHitResult Hit;
        if (World && World->LineTraceSingleByChannel(Hit, From, From - FVector(0.0, 0.0, 1000.0), ECC_WorldDynamic, Query))
        {
            const UPhysicalMaterial* Material = Hit.PhysMaterial.IsValid() ? Hit.PhysMaterial.Get() : Default;
            Sum += Material ? Material->Friction : 1.0, ++Hits;
        }
    }
    return Hits ? Sum / Hits : (Default ? Default->Friction : 1.0);
}

/** The step Chaos's vehicle simulation takes: the async physics step, else one frame. */
double PhysicsStep(double Fps, bool& bOutAsync)
{
    const UPhysicsSettings* Settings = GetDefault<UPhysicsSettings>();
    bOutAsync = Reflect::NumberOf(Settings, UPhysicsSettings::StaticClass(), TEXT("bTickPhysicsAsync"), 0.0) != 0.0;
    const double Async = Reflect::NumberOf(Settings, UPhysicsSettings::StaticClass(), TEXT("AsyncFixedTimeStepSize"), 1.0 / 30.0);
    return bOutAsync && Async > 0.0 ? Async : 1.0 / FMath::Max(1.0, Fps);
}
bool HandleAuditVehicle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    const bool Play = McpHandlerUtils::IsPlaySessionRunning();
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    AActor* Actor = World && !Name.IsEmpty() ? FindActorByNameInWorldForMcp(World, Name, true) : nullptr;
    if (!Actor)
    {
        Bridge.SendAutomationError(Socket, RequestId, !World ? TEXT("No editor world.") : Name.IsEmpty() ? TEXT("actorName names the vehicle to audit.") : *FString::Printf(TEXT("No actor %s in the %s world."), *Name, Play ? TEXT("Play") : TEXT("editor")),
                                   !World ? TEXT("EDITOR_NOT_READY") : Name.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    FAuditOptions Options;
    const double Dt = PhysicsStep(GetJsonNumberField(Payload, TEXT("physicsFps"), 60.0), Options.bAsyncPhysics);
    FCar Car;
    FString Why, Code;
    if (!ReadCar(*Actor, Dt, 1.0, Car, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    Car.Model.Surface = Payload->HasTypedField<EJson::Number>(TEXT("surfaceFriction")) ? GetJsonNumberField(Payload, TEXT("surfaceFriction"), 1.0) : GroundFriction(*Actor, Car);
    FString Measured;
    TArray<TSharedPtr<FJsonValue>> States;
    UPrimitiveComponent* Root = Play ? Cast<UPrimitiveComponent>(Actor->GetRootComponent()) : nullptr; // GetPhysicsLinearVelocity is not const on older engines
    if (Root && !Root->IsSimulatingPhysics())
    {
        // Chaos steps the wheels of a dynamic body only: a kinematic one's states stay as they were made
        Measured = TEXT("the car's body does not simulate physics, so Chaos runs none of its wheels and their states say nothing");
    }
    else if (Root)
    {
        ReadWheelStates(Car, Root->GetPhysicsLinearVelocity().Size() < 5.0, States, Measured);
    }
    const TArray<TSharedPtr<FJsonValue>>* Speeds = nullptr;
    if (Payload->TryGetArrayField(TEXT("speedsKmh"), Speeds) && Speeds->Num() > 0)
    {
        Options.SpeedsKmh.Reset();
        for (const TSharedPtr<FJsonValue>& Each : *Speeds)
        {
            Options.SpeedsKmh.Add(FMath::Max(1.0, Each->AsNumber()));
        }
    }
    Options.ProveKmh = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("proveKmh"), 0.0));
    Options.ProofSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("proofSeconds"), 300.0), 1.0, 3600.0);
    Options.SteerMax = FMath::Clamp(GetJsonNumberField(Payload, TEXT("steerMax"), 1.0), 0.01, 1.0);
    Options.SideSlipMaxDeg = FMath::Clamp(GetJsonNumberField(Payload, TEXT("sideSlipMaxDeg"), 10.0), 0.5, 60.0);
    FCar Plain = Car;
    Plain.Movement = nullptr; // judged off the game thread on plain data
    const FString Label = Actor->GetActorLabel();
    McpPhysicsLatent::Run<TSharedPtr<FJsonObject>>(Bridge, RequestId, TEXT("animation_physics audit_vehicle"), [Plain, Options]() { return AuditCar(Plain, Options); },
        [Socket, RequestId, Label, Play, States, Measured](UEngineWireSubsystem& Self, TSharedPtr<FJsonObject>& Audit) {
            Audit->SetStringField(TEXT("actor"), Label);
            Audit->SetStringField(TEXT("world"), Play ? TEXT("play") : TEXT("editor"));
            if (States.Num() > 0)
            {
                Audit->SetArrayField(TEXT("wheelStates"), States);
            }
            if (!Measured.IsEmpty())
            {
                Audit->SetStringField(TEXT("loadsNotMeasured"), Measured);
            }
            McpHandlerUtils::MarkNoAssetsChanged(Audit);
            Self.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Vehicle audited: %s."), *GetJsonStringField(Audit, TEXT("verdict"))), Audit);
        });
    return true;
}
} // namespace McpVehicle
