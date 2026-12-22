// Copyright (c) 2025 EngineWire Contributors
//
// A placed Chaos wheeled vehicle read into the handling model (McpVehicleRead.h).
//   Wheels: each WheelSetups entry's class default object and bone, placed where Chaos places them
//   (UChaosVehicleMovementComponent::LocateBoneOffset: the bone's ref pose times the mesh's scale, in the root body's
//   frame, plus the wheel's Offset and the setup's AdditionalOffset), measured from the centre of mass.
//   Mass and yaw inertia: the movement component's Mass, the body's inertia times InertiaTensorScale and the mass ratio
//   (UChaosVehicleMovementComponent::UpdateMassProperties); its centre of mass, or CenterOfMassOverride where enabled.
//   Loads: Chaos's resting force (FSuspensionUtility::ComputeSprungMasses on the resting positions, times g); the spring
//   force at rest from statics (each spring's share of the weight about the centre of mass), or read from the running
//   game; the lateral transfer per unit lateral acceleration from roll statics: the moment m a h shared between axles
//   by roll stiffness (SpringRate times track squared, times 1 + 2 RollbarScaling WheelLoadRatio, Chaos's rollbar
//   pushing on the difference of the two wheels' loads).

#include "Vehicle/McpVehicleRead.h"

#include "Vehicle/McpVehicleReflect.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Components/SkinnedMeshComponent.h"
#include "Curves/CurveFloat.h"
#include MCP_SKINNED_ASSET_HEADER
#include "GameFramework/Actor.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicsEngine/BodySetup.h"
#include "SuspensionUtility.h"
#include "VehicleUtility.h"

namespace McpVehicle
{
namespace
{
using namespace Reflect;

UActorComponent* MovementOf(const AActor& Car)
{
    for (UActorComponent* Component : Car.GetComponents())
    {
        for (const UClass* Class = Component ? Component->GetClass() : nullptr; Class; Class = Class->GetSuperClass())
        {
            if (Class->GetPathName() == TEXT("/Script/ChaosVehicles.ChaosWheeledVehicleMovementComponent"))
            {
                return Component;
            }
        }
    }
    return nullptr;
}

/** Chaos's LocateBoneOffset: the bone's position in the root body's frame, plus Extra. */
FVector LocateBone(const USkinnedMeshComponent& Mesh, FName Bone, const FVector& Extra)
{
    const auto* Asset = MCP_SKINNED_ASSET_OF(Mesh);
    if (Bone.IsNone() || !Asset)
    {
        return Extra;
    }
    const FVector BonePosition = Asset->GetComposedRefPoseMatrix(Bone).GetOrigin() * Mesh.GetRelativeScale3D();
    FMatrix RootBody = FMatrix::Identity;
    if (const FBodyInstance* Body = Mesh.GetBodyInstance(); Body && Body->BodySetup.IsValid())
    {
        RootBody = Asset->GetComposedRefPoseMatrix(Body->BodySetup->BoneName);
    }
    return Extra + RootBody.InverseTransformPosition(BonePosition);
}

/** The roll statics: per wheel, its spring force gained per unit lateral acceleration (outside wheels gain). */
void TransferOf(FCar& Out, const TArray<FVector>& Rest, const TArray<double>& SpringRate, const TArray<double>& Rollbar)
{
    FVehicle& V = Out.Model;
    struct FAxle { TArray<int32> Wheels; double Track = 0.0, Stiffness = 0.0, Factor = 1.0; };
    FAxle Axles[2];
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        Axles[V.Wheels[I].Axle].Wheels.Add(I);
    }
    double Total = 0.0;
    for (FAxle& Axle : Axles)
    {
        if (Axle.Wheels.Num() < 2)
        {
            continue;
        }
        double Lo = TNumericLimits<double>::Max(), Hi = TNumericLimits<double>::Lowest(), Rate = 0.0;
        for (const int32 I : Axle.Wheels)
        {
            Lo = FMath::Min(Lo, Rest[I].Y), Hi = FMath::Max(Hi, Rest[I].Y), Rate += SpringRate[I] / Axle.Wheels.Num();
        }
        Axle.Track = Hi - Lo;
        // Chaos's rollbar only acts on an axle of two wheels
        Axle.Factor = Axle.Wheels.Num() == 2 ? 1.0 + 2.0 * Rollbar[Axle.Wheels[0]] * V.Wheels[Axle.Wheels[0]].LoadRatio : 1.0;
        Axle.Stiffness = Rate * Axle.Track * Axle.Track * Axle.Factor;
        Total += Axle.Stiffness;
    }
    for (const FAxle& Axle : Axles)
    {
        if (Axle.Wheels.Num() < 2 || Total <= 0.0 || Axle.Track <= 0.0)
        {
            continue;
        }
        // the axle's share of m a h, carried by springs at +-track/2 and its rollbar: s t (1 + 2 FV r) = w m a h
        const double PerWheel = Axle.Stiffness / Total * V.Mass * Out.ComHeight / (Axle.Track * Axle.Factor) * 2.0 / Axle.Wheels.Num();
        for (const int32 I : Axle.Wheels)
        {
            // turning right (a > 0 towards +y), the left wheels (y < 0) are outside
            V.Wheels[I].Transfer = V.Wheels[I].Y < 0.0 ? PerWheel : -PerWheel;
        }
    }
}
} // namespace

void ReadSlip(const UObject& Wheel, FWheel& W)
{
    const UClass* WheelType = Wheel.GetClass();
    // Chaos holds CorneringStiffness x 10000 (FChaosVehicleWheel::GetPhysicsWheelConfig)
    W.Stiffness = NumberOf(&Wheel, WheelType, TEXT("CorneringStiffness"), 1000.0) * 10000.0;
    W.Friction = NumberOf(&Wheel, WheelType, TEXT("FrictionForceMultiplier"), 2.0);
    W.Graph = FGraph();
    if (const FRuntimeFloatCurve* Graph = StructOf<FRuntimeFloatCurve>(&Wheel, WheelType, TEXT("LateralSlipGraph"), FRuntimeFloatCurve::StaticStruct());
        Graph && Graph->GetRichCurveConst() && Graph->GetRichCurveConst()->GetNumKeys() > 0)
    {
        // as FChaosVehicleWheel::FillWheelSetup samples it: from 0 to the last key's time, times 10000
        const FRichCurve& Curve = *Graph->GetRichCurveConst();
        float MinTime = 0.0f, MaxTime = 0.0f;
        Curve.GetTimeRange(MinTime, MaxTime);
        W.Graph.X = ChaosSamplePoints(MaxTime);
        for (const double X : W.Graph.X)
        {
            W.Graph.Y.Add(static_cast<double>(Curve.Eval(static_cast<float>(X)) * 10000.0f));
        }
        if (W.Graph.IsEmpty())
        {
            W.Graph = FGraph();
        }
    }
}

bool ReadCar(AActor& Car, double PhysicsDt, double SurfaceFriction, FCar& Out, FString& Why, FString& Code)
{
    Out = FCar();
    UActorComponent* Movement = MovementOf(Car);
    USkinnedMeshComponent* Mesh = Cast<USkinnedMeshComponent>(Car.GetRootComponent());
    const FBodyInstance* Body = Mesh ? Mesh->GetBodyInstance() : nullptr;
    // a body whose collision has no physics (NoCollision, a skeletal mesh component's own default, or QueryOnly) is in no
    // physics scene once Play begins, so Chaos drives nothing; in the editor it holds no mass of its own to read
    if (Movement && Mesh && !CollisionEnabledHasPhysics(Mesh->GetCollisionEnabled()))
    {
        Code = TEXT("NOT_A_VEHICLE");
        Why = FString::Printf(TEXT("%s's root body %s collides without physics (collision preset %s), so in Play it has no physics body for Chaos to "
                                   "drive: give it a preset with physics, such as Vehicle or PhysicsActor."),
                              *Car.GetActorLabel(), *Mesh->GetName(), *Mesh->GetCollisionProfileName().ToString());
        return false;
    }
    if (!Movement || !Mesh || !Body || !Body->IsValidBodyInstance())
    {
        Code = TEXT("NOT_A_VEHICLE");
        Why = FString::Printf(TEXT("%s is no Chaos wheeled vehicle with a simulating skeletal mesh body at its root."), *Car.GetActorLabel());
        return false;
    }
    Out.Movement = Movement;
    const UClass* Type = Movement->GetClass();
    const FArrayProperty* Setups = CastField<FArrayProperty>(Type->FindPropertyByName(TEXT("WheelSetups")));
    const FStructProperty* SetupType = Setups ? CastField<FStructProperty>(Setups->Inner) : nullptr;
    if (!SetupType)
    {
        Code = TEXT("NOT_A_VEHICLE");
        Why = TEXT("The movement component has no WheelSetups.");
        return false;
    }
    FVehicle& V = Out.Model;
    V.Dt = PhysicsDt, V.Surface = SurfaceFriction;
    V.Gravity = Car.GetWorld() ? -Car.GetWorld()->GetGravityZ() : 980.0;
    V.Mass = NumberOf(Movement, Type, TEXT("Mass"), Body->GetBodyMass());
    const FVector* Scale = StructOf<FVector>(Movement, Type, TEXT("InertiaTensorScale"), TBaseStructure<FVector>::Get());
    V.Iz = Body->GetBodyInertiaTensor().Z * (Scale ? Scale->Z : 1.0) * V.Mass / FMath::Max(Body->GetBodyMass(), UE_SMALL_NUMBER);
    // the centre of mass in the root body's frame (where the wheels are placed)
    FVector Com = Body->GetUnrealWorldTransform().InverseTransformPosition(Body->GetCOMPosition());
    if (NumberOf(Movement, Type, TEXT("bEnableCenterOfMassOverride"), 0.0) != 0.0)
    {
        const FVector* Override = StructOf<FVector>(Movement, Type, TEXT("CenterOfMassOverride"), TBaseStructure<FVector>::Get());
        Com = (Override ? *Override : FVector::ZeroVector) + Body->COMNudge;
    }
    FScriptArrayHelper Wheels(Setups, Setups->ContainerPtrToValuePtr<void>(Movement));
    TArray<FVector> Rest;
    TArray<double> SpringRate, Rollbar, Contact;
    for (int32 I = 0; I < Wheels.Num(); ++I)
    {
        const void* Setup = Wheels.GetRawPtr(I);
        const FClassProperty* ClassField = CastField<FClassProperty>(SetupType->Struct->FindPropertyByName(TEXT("WheelClass")));
        const UClass* WheelClass = ClassField ? Cast<UClass>(ClassField->GetObjectPropertyValue_InContainer(Setup)) : nullptr;
        const UObject* Wheel = WheelClass ? WheelClass->GetDefaultObject() : nullptr;
        if (!Wheel)
        {
            Code = TEXT("NOT_A_VEHICLE");
            Why = FString::Printf(TEXT("Wheel %d has no wheel class."), I);
            return false;
        }
        const UClass* WheelType = Wheel->GetClass();
        const FNameProperty* BoneField = CastField<FNameProperty>(SetupType->Struct->FindPropertyByName(TEXT("BoneName")));
        const FVector* Extra = StructOf<FVector>(Setup, SetupType->Struct, TEXT("AdditionalOffset"), TBaseStructure<FVector>::Get());
        const FVector* Offset = StructOf<FVector>(Wheel, WheelType, TEXT("Offset"), TBaseStructure<FVector>::Get());
        const FVector At = LocateBone(*Mesh, BoneField ? BoneField->GetPropertyValue_InContainer(Setup) : NAME_None,
                                      (Offset ? *Offset : FVector::ZeroVector) + (Extra ? *Extra : FVector::ZeroVector));
        Rest.Add(At);
        FWheel W;
        W.Bone = BoneField ? BoneField->GetPropertyValue_InContainer(Setup) : NAME_None;
        W.X = At.X - Com.X, W.Y = At.Y - Com.Y;
        ReadSlip(*Wheel, W);
        W.SideSlip = NumberOf(Wheel, WheelType, TEXT("SideSlipModifier"), 1.0);
        W.LoadRatio = NumberOf(Wheel, WheelType, TEXT("WheelLoadRatio"), 0.5);
        W.bSteers = NumberOf(Wheel, WheelType, TEXT("bAffectedBySteering"), 0.0) != 0.0;
        W.MaxSteer = FMath::DegreesToRadians(NumberOf(Wheel, WheelType, TEXT("MaxSteerAngle"), 50.0));
        // EAxleType: Front, Rear (Undefined goes by the wheel's x)
        const double Axle = NumberOf(Wheel, WheelType, TEXT("AxleType"), 0.0);
        W.Axle = Axle == 1.0 ? 0 : Axle == 2.0 ? 1 : (W.X >= 0.0 ? 0 : 1);
        V.Wheels.Add(W);
        SpringRate.Add(NumberOf(Wheel, WheelType, TEXT("SpringRate"), 250.0));
        Rollbar.Add(NumberOf(Wheel, WheelType, TEXT("RollbarScaling"), 0.15));
        Contact.Add(At.Z - NumberOf(Wheel, WheelType, TEXT("WheelRadius"), 32.0));
        Out.MaxSteerDeg.Add(FMath::RadiansToDegrees(W.MaxSteer));
        Out.Side.Add(At.Y);
        Out.WheelClasses.Add(WheelClass->GetPathName());
    }
    if (V.Wheels.Num() < 3)
    {
        Code = TEXT("NOT_A_VEHICLE");
        Why = FString::Printf(TEXT("%s has %d wheels: the handling model needs at least three."), *Car.GetActorLabel(), V.Wheels.Num());
        return false;
    }
    double Ground = 0.0;
    for (const double Each : Contact)
    {
        Ground += Each / Contact.Num();
    }
    Out.ComHeight = FMath::Max(0.0, Com.Z - Ground);
    V.Height = Out.ComHeight;
    // Chaos's resting forces: sprung masses about the body's origin; the springs at rest: about the centre of mass
    TArray<float> Resting, Shares;
    if (!FSuspensionUtility::ComputeSprungMasses(Rest, V.Mass, Resting))
    {
        Resting.Init(V.Mass / V.Wheels.Num(), V.Wheels.Num());
    }
    if (!FSuspensionUtility::ComputeSprungMasses(Rest, Com, V.Mass, Shares))
    {
        Shares.Init(V.Mass / V.Wheels.Num(), V.Wheels.Num());
    }
    for (int32 I = 0; I < V.Wheels.Num(); ++I)
    {
        V.Wheels[I].Resting = Resting[I] * V.Gravity;
        Out.StaticShare.Add(Shares[I] / V.Mass);
        V.Wheels[I].Static = Shares[I] * V.Gravity;
    }
    TransferOf(Out, Rest, SpringRate, Rollbar);
    Out.Rest = Rest;
    ReadSteering(*Movement, Rest, Out.Steering);
    // downforce: Chaos's FSimpleAerodynamicsSim, 0.5 A Cl rho v^2 at the centre of mass, A = ChassisWidth x ChassisHeight
    const double Area = NumberOf(Movement, Type, TEXT("ChassisWidth"), 180.0) * NumberOf(Movement, Type, TEXT("ChassisHeight"), 140.0) * 1e-4;
    Out.LiftConstant = 0.5 * Area * NumberOf(Movement, Type, TEXT("DownforceCoefficient"), 0.3) * Chaos::RealWorldConsts::AirDensity() * 100.0;
    for (const TCHAR* Control : {TEXT("TorqueControl"), TEXT("TargetRotationControl"), TEXT("StabilizeControl")})
    {
        const UScriptStruct* ControlType = nullptr;
        const void* Config = NestedOf(Movement, Type, Control, ControlType);
        if (Config && NumberOf(Config, ControlType, TEXT("Enabled"), 0.0) != 0.0)
        {
            Out.Unmodelled.Add(FString::Printf(TEXT("%s (its torques on the body)"), Control));
        }
    }
    return true;
}

FVehicle ModelAt(const FCar& Car, double Speed)
{
    FVehicle Out = Car.Model;
    const double Down = Car.LiftConstant * FMath::Square(Speed / 100.0);
    for (int32 I = 0; I < Out.Wheels.Num(); ++I)
    {
        Out.Wheels[I].Static += Down * Car.StaticShare[I];
    }
    return Out;
}
} // namespace McpVehicle
