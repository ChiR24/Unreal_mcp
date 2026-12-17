// Copyright (c) 2025 EngineWire Contributors
//
// compile_flight's request read into an aircraft (McpFlightSpec.h): the actor (its physics body is read from it each
// time it is needed, never kept), the geometry, the derivatives given over the defaults (a Navion-like light aircraft,
// Nelson, Flight Stability and Automatic Control, appendix B), the trim speed and what to prove; and the body made one
// Chaos flies as the model assumes.

#include "Flight/McpFlightSpec.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Flight/McpFlightDirector.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"
#include "Orbits/McpOrbitSpec.h"
#include "PhysicsEngine/BodyInstance.h"

namespace McpFlight
{
namespace
{
using McpOrbit::Refuse;

double Positive(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Key, double Default = 0.0) { return GetJsonNumberField(Payload, Key, Default); }

double Radians(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Key, double DefaultDeg)
{
    return FMath::DegreesToRadians(GetJsonNumberField(Payload, Key, DefaultDeg));
}
} // namespace

bool ReadFlightSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code)
{
    const FString Name = GetJsonStringField(Payload, TEXT("aircraft"));
    AActor* Aircraft = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name, false);
    if (!Aircraft)
    {
        return Refuse(Why, Code, Name.IsEmpty() ? FString(TEXT("aircraft must name the actor to fly.")) : FString::Printf(TEXT("No actor '%s' in the level."), *Name),
                      Name.IsEmpty() ? TEXT("INVALID_ARGUMENT") : TEXT("ACTOR_NOT_FOUND"));
    }
    if (!BodyOf(*Aircraft))
    {
        return Refuse(Why, Code, FString::Printf(TEXT("%s has no primitive component at its root for Chaos to fly."), *Aircraft->GetActorLabel()), TEXT("NO_PHYSICS_BODY"));
    }
    Out.Aircraft = Aircraft;
    Out.AircraftLabel = Aircraft->GetActorLabel();
    FAircraft& A = Out.Model;
    A.Area = Positive(Payload, TEXT("wingAreaCm2"));
    A.Chord = Positive(Payload, TEXT("chordCm"));
    A.Span = Positive(Payload, TEXT("spanCm"));
    A.Rho = Positive(Payload, TEXT("airDensityKgM3"), 1.225) * 1e-6;
    A.MaxThrust = Positive(Payload, TEXT("maxThrustN")) * 100.0; // N = 100 kg cm/s^2
    A.StallAlpha = Radians(Payload, TEXT("stallAlphaDeg"), 15.5);
    A.MaxElevator = Radians(Payload, TEXT("maxElevatorDeg"), 20.0);
    A.MaxAileron = Radians(Payload, TEXT("maxAileronDeg"), 20.0);
    A.MaxRudder = Radians(Payload, TEXT("maxRudderDeg"), 20.0);
    A.Gravity = -World.GetGravityZ();
    Out.Speed = Positive(Payload, TEXT("speedCms"));
    if (A.Area <= 0.0 || A.Chord <= 0.0 || A.Span <= 0.0 || A.Rho <= 0.0 || A.MaxThrust < 0.0 || Out.Speed <= 0.0 || A.StallAlpha <= 0.0 || A.Gravity <= 0.0)
    {
        return Refuse(Why, Code, TEXT("compile_flight needs speedCms, wingAreaCm2, chordCm and spanCm above 0, maxThrustN of 0 or more, a positive air density and stall, and gravity pulling down."),
                      TEXT("INVALID_ARGUMENT"));
    }
    const TSharedPtr<FJsonObject>* Derivatives = nullptr;
    if (Payload->TryGetObjectField(TEXT("derivatives"), Derivatives))
    {
        for (const auto& Each : (*Derivatives)->Values)
        {
            // the coefficients are the fields named C... and K; the geometry has keys of its own above
            const FField* Field = Fields().FindByPredicate([&Each](const FField& F) { return Each.Key == F.Key && (F.Key[0] == TEXT('C') || Each.Key == TEXT("K")); });
            double Value = 0.0;
            if (!Field || !Each.Value->TryGetNumber(Value) || !FMath::IsFinite(Value))
            {
                return Refuse(Why, Code, FString::Printf(TEXT("derivatives.%s is not a stability derivative of the model (CL0, CLa, CLq, CLde, CD0, K, Cm0, Cma, Cmq, Cmde, CYb, CYdr, Clb, Clp, Clr, Clda, Cldr, Cnb, Cnp, Cnr, Cnda, Cndr) or not a number."),
                                                         *Each.Key),
                              TEXT("INVALID_ARGUMENT"));
            }
            A.*Field->Member = Value;
        }
    }
    const FString Category = GetJsonStringField(Payload, TEXT("category"), TEXT("B")).ToUpper();
    if (Category.Len() != 1 || !FString(TEXT("ABC")).Contains(Category))
    {
        return Refuse(Why, Code, TEXT("category is the MIL-F-8785C flight phase: A (combat, precise tracking), B (cruise, climb) or C (take-off, approach, landing)."), TEXT("INVALID_ARGUMENT"));
    }
    Out.Category = Category[0];
    Out.bTune = GetJsonBoolField(Payload, TEXT("tune"), false);
    Out.GustCms = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("gustCms"), 0.0));
    Out.MassKg = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("massKg"), 0.0));
    Out.Inertia = ExtractVectorField(Payload, TEXT("inertiaKgCm2"), FVector::ZeroVector);
    if (!Out.Inertia.IsZero() && Out.Inertia.GetMin() <= 0.0)
    {
        return Refuse(Why, Code, TEXT("inertiaKgCm2 is three moments above 0, about the body's x, y and z."), TEXT("INVALID_ARGUMENT"));
    }
    const FVector& I = Out.Inertia;
    if (!I.IsZero() && FMath::Min3(I.Y + I.Z - I.X, I.X + I.Z - I.Y, I.X + I.Y - I.Z) <= 0.0)
    {
        return Refuse(Why, Code, TEXT("inertiaKgCm2 breaks the triangle inequality (each moment must be less than the sum of the other two), as no rigid body can."), TEXT("INVALID_ARGUMENT"));
    }
    return true;
}

bool PrepareBody(AActor& Aircraft, FSpec& Spec, FString& Why)
{
    // read now: an undo since the last call may have rerun a Blueprint aircraft's construction script, making its root anew
    UPrimitiveComponent* Root = BodyOf(Aircraft);
    if (!Root)
    {
        Why = FString::Printf(TEXT("%s has no primitive component at its root for Chaos to fly."), *Aircraft.GetActorLabel());
        return false;
    }
    UPrimitiveComponent& Body = *Root;
    Body.Modify();
    Body.SetMobility(EComponentMobility::Movable);
    Body.SetSimulatePhysics(true);
    Body.SetEnableGravity(true);
    Body.SetLinearDamping(0.0f);
    Body.SetAngularDamping(0.0f);
#if MCP_HAS_BODY_INERTIA_CONDITIONING
    Body.BodyInstance.SetInertiaConditioningEnabled(false); // it raises the solver's inertia unseen, away from the model's
#endif
    if (Spec.MassKg > 0.0)
    {
        Body.SetMassOverrideInKg(NAME_None, static_cast<float>(Spec.MassKg), true);
    }
    Body.RecreatePhysicsState();
    if (!Spec.Inertia.IsZero())
    {
        // Chaos scales the inertia as if the shapes were stretched by InertiaTensorScale: each moment's share
        // d_i = (Ix + Iy + Iz) / 2 - I_i (the m s_i^2 / 12 of the equivalent box) goes as the scale squared, with or
        // without the mass scaling some versions add. Each round reads the moments back and moves the scale by
        // sqrt(target share / held share); without the mass term one round is exact, with it the rounds contract.
        // each share above 0: ReadFlightSpec refused moments breaking the triangle inequality
        const FVector Target = Spec.Inertia;
        const FVector Share = FVector(Target.Y + Target.Z - Target.X, Target.X + Target.Z - Target.Y, Target.X + Target.Y - Target.Z) * 0.5;
        Body.BodyInstance.InertiaTensorScale = FVector::OneVector;
        Body.RecreatePhysicsState();
        for (int32 Round = 0; Round < 8; ++Round)
        {
            FAircraft Now = Spec.Model;
            double Ratio = 0.0;
            if (!MassOf(Body, Now, Ratio, Why))
            {
                return false;
            }
            const FVector Held = FVector(Now.Iy + Now.Iz - Now.Ix, Now.Ix + Now.Iz - Now.Iy, Now.Ix + Now.Iy - Now.Iz) * 0.5;
            if (Held.GetMin() <= 0.0)
            {
                Why = FString::Printf(TEXT("The collision of %s is flat along an axis, so its inertia cannot be scaled to inertiaKgCm2: give it thickness on every axis."), *Aircraft.GetActorLabel());
                return false;
            }
            const FVector Step(FMath::Sqrt(Share.X / Held.X), FMath::Sqrt(Share.Y / Held.Y), FMath::Sqrt(Share.Z / Held.Z));
            if ((Step - FVector::OneVector).GetAbsMax() < 1e-5)
            {
                break;
            }
            Body.BodyInstance.InertiaTensorScale *= Step;
            Body.RecreatePhysicsState();
        }
    }
    if (!MassOf(Body, Spec.Model, Spec.ProductRatio, Why))
    {
        return false;
    }
    const FVector Held(Spec.Model.Ix, Spec.Model.Iy, Spec.Model.Iz);
    if (!Spec.Inertia.IsZero() && ((Held - Spec.Inertia) / Spec.Inertia).GetAbsMax() > 1e-3)
    {
        Why = FString::Printf(TEXT("The body holds inertia (%.6g, %.6g, %.6g) kg cm2, not the inertiaKgCm2 asked."), Held.X, Held.Y, Held.Z);
        return false;
    }
    return true;
}
} // namespace McpFlight
