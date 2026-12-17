// Copyright (c) 2025 EngineWire Contributors
//
// The aircraft a placed flight director flies, read back from its variables, the body of the aircraft it names and the
// world (McpFlightDirector.h).

#include "Flight/McpFlightDirector.h"

#include "Components/PrimitiveComponent.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "PhysicsEngine/BodyInstance.h"

namespace McpFlight
{
TConstArrayView<FField> Fields()
{
    static const FField All[] = {
        {TEXT("wingAreaCm2"), TEXT("FlightArea"), &FAircraft::Area}, {TEXT("chordCm"), TEXT("FlightChord"), &FAircraft::Chord},
        {TEXT("spanCm"), TEXT("FlightSpan"), &FAircraft::Span}, {TEXT("airDensity"), TEXT("FlightRho"), &FAircraft::Rho},
        {TEXT("maxThrust"), TEXT("FlightMaxThrust"), &FAircraft::MaxThrust}, {TEXT("CL0"), TEXT("FlightCL0"), &FAircraft::CL0},
        {TEXT("CLa"), TEXT("FlightCLa"), &FAircraft::CLa}, {TEXT("CLq"), TEXT("FlightCLq"), &FAircraft::CLq},
        {TEXT("CLde"), TEXT("FlightCLde"), &FAircraft::CLde}, {TEXT("CD0"), TEXT("FlightCD0"), &FAircraft::CD0},
        {TEXT("K"), TEXT("FlightK"), &FAircraft::K}, {TEXT("Cm0"), TEXT("FlightCm0"), &FAircraft::Cm0},
        {TEXT("Cma"), TEXT("FlightCma"), &FAircraft::Cma}, {TEXT("Cmq"), TEXT("FlightCmq"), &FAircraft::Cmq},
        {TEXT("Cmde"), TEXT("FlightCmde"), &FAircraft::Cmde}, {TEXT("CYb"), TEXT("FlightCYb"), &FAircraft::CYb},
        {TEXT("CYdr"), TEXT("FlightCYdr"), &FAircraft::CYdr}, {TEXT("Clb"), TEXT("FlightClb"), &FAircraft::Clb},
        {TEXT("Clp"), TEXT("FlightClp"), &FAircraft::Clp}, {TEXT("Clr"), TEXT("FlightClr"), &FAircraft::Clr},
        {TEXT("Clda"), TEXT("FlightClda"), &FAircraft::Clda}, {TEXT("Cldr"), TEXT("FlightCldr"), &FAircraft::Cldr},
        {TEXT("Cnb"), TEXT("FlightCnb"), &FAircraft::Cnb}, {TEXT("Cnp"), TEXT("FlightCnp"), &FAircraft::Cnp},
        {TEXT("Cnr"), TEXT("FlightCnr"), &FAircraft::Cnr}, {TEXT("Cnda"), TEXT("FlightCnda"), &FAircraft::Cnda},
        {TEXT("Cndr"), TEXT("FlightCndr"), &FAircraft::Cndr}, {TEXT("maxElevator"), TEXT("FlightMaxElevator"), &FAircraft::MaxElevator},
        {TEXT("maxAileron"), TEXT("FlightMaxAileron"), &FAircraft::MaxAileron}, {TEXT("maxRudder"), TEXT("FlightMaxRudder"), &FAircraft::MaxRudder},
        {TEXT("stallAlpha"), TEXT("FlightStallAlpha"), &FAircraft::StallAlpha}};
    return All;
}

UPrimitiveComponent* BodyOf(const AActor& Actor) { return Cast<UPrimitiveComponent>(Actor.GetRootComponent()); }

bool IsFlightDirector(const UClass& Class) { return Class.FindPropertyByName(Vars::Aircraft) && Class.FindPropertyByName(Vars::Body); }

bool IsFlightDirector(const AActor& Actor) { return IsFlightDirector(*Actor.GetClass()); }

AActor* FlownBy(const AActor& Director)
{
    const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Vars::Aircraft));
    // a deleted aircraft is none: one moved to another level is a copy, and the director still names the original
    AActor* Aircraft = Slot ? Cast<AActor>(Slot->GetObjectPropertyValue_InContainer(&Director)) : nullptr;
    return IsValid(Aircraft) ? Aircraft : nullptr;
}

bool MassOf(const UPrimitiveComponent& Body, FAircraft& Out, double& OutProductRatio, FString& Why)
{
    const FBodyInstance* Instance = Body.GetBodyInstance();
    if (!Instance || !Instance->IsValidBodyInstance())
    {
        Why = FString::Printf(TEXT("%s has no physics body: give it collision that Chaos can simulate."), *Body.GetOwner()->GetActorLabel());
        return false;
    }
    const FVector Principal = Instance->GetBodyInertiaTensor();
    Out.Mass = Instance->GetBodyMass();
    Out.Ix = Principal.X, Out.Iy = Principal.Y, Out.Iz = Principal.Z;
    if (Out.Mass <= 0.0 || Out.Ix <= 0.0 || Out.Iy <= 0.0 || Out.Iz <= 0.0)
    {
        Why = FString::Printf(TEXT("The body of %s has no mass or inertia: give it a collision shape that counts toward mass."), *Body.GetOwner()->GetActorLabel());
        return false;
    }
    // the inertia about the body's own axes: R diag(I) R^T, R taking the principal (mass space) axes to the body's
    const FQuat ToBody = Body.GetComponentQuat().Inverse() * Instance->GetMassSpaceToWorldSpace().GetRotation();
    const FVector Axes[3] = {ToBody.RotateVector(FVector::XAxisVector), ToBody.RotateVector(FVector::YAxisVector), ToBody.RotateVector(FVector::ZAxisVector)};
    double I[3][3];
    for (int32 Row = 0; Row < 3; ++Row)
    {
        for (int32 Col = 0; Col < 3; ++Col)
        {
            I[Row][Col] = Axes[0][Row] * Principal.X * Axes[0][Col] + Axes[1][Row] * Principal.Y * Axes[1][Col] + Axes[2][Row] * Principal.Z * Axes[2][Col];
        }
    }
    OutProductRatio = 0.0;
    for (int32 Row = 0; Row < 3; ++Row)
    {
        for (int32 Col = Row + 1; Col < 3; ++Col)
        {
            OutProductRatio = FMath::Max(OutProductRatio, FMath::Abs(I[Row][Col]) / FMath::Sqrt(I[Row][Row] * I[Col][Col]));
        }
    }
    // the model's moments are about the body's own axes
    Out.Ix = I[0][0], Out.Iy = I[1][1], Out.Iz = I[2][2];
    return true;
}

bool ReadDirector(const AActor& Director, FAircraft& Out, double& OutSpeed, double& OutProductRatio, FString& Why)
{
    const McpRecipeSteps::FVars V(*Director.GetClass(), &Director);
    for (const FField& F : Fields())
    {
        if (!V.Scalar(F.Var, Out.*F.Member))
        {
            Why = FString::Printf(TEXT("%s holds no aircraft (no %s variable)."), *Director.GetActorLabel(), F.Var);
            return false;
        }
    }
    if (!V.Scalar(Vars::TrimSpeed, OutSpeed))
    {
        Why = FString::Printf(TEXT("%s holds no trim speed (%s)."), *Director.GetActorLabel(), Vars::TrimSpeed);
        return false;
    }
    // the body of the aircraft as it stands now, never one held: the director reads it the same way when Play begins
    const AActor* Aircraft = FlownBy(Director);
    const UPrimitiveComponent* Body = Aircraft ? BodyOf(*Aircraft) : nullptr;
    if (!Body)
    {
        Why = Aircraft ? FString::Printf(TEXT("The aircraft %s flies has no primitive component at its root for Chaos to fly."), *Director.GetActorLabel())
                       : FString::Printf(TEXT("%s flies no aircraft (%s is empty)."), *Director.GetActorLabel(), Vars::Aircraft);
        return false;
    }
    const UWorld* World = Director.GetWorld();
    Out.Gravity = World ? -World->GetGravityZ() : 980.0;
    return MassOf(*Body, Out, OutProductRatio, Why);
}
} // namespace McpFlight
