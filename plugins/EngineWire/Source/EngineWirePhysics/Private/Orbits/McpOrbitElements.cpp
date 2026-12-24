// Copyright (c) 2025 EngineWire Contributors
//
// One body's orbit for compile_orbits (McpOrbitSpec.h): from its elements, from its placement, or by Lambert.

#include "Orbits/McpOrbitSpec.h"

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "GameFramework/Actor.h"

namespace McpOrbit
{
namespace
{
constexpr double Deg = McpValidated::Pi / 180.0;

/** The mean anomaly of the true anomaly Nu (degrees) on an ellipse of eccentricity E. */
double MeanFromTrue(double NuDeg, double E)
{
    const double Nu = NuDeg * Deg;
    const double Ecc = FMath::Atan2(FMath::Sqrt(1.0 - E * E) * FMath::Sin(Nu), E + FMath::Cos(Nu));
    return Ecc - E * FMath::Sin(Ecc);
}

/** The body before Before whose actor is Name, by label or object name (as a parent is found). */
int32 IndexOf(const TArray<AActor*>& Actors, const FString& Name, int32 Before)
{
    for (int32 Index = 0; Index < Before && Index < Actors.Num(); ++Index)
    {
        if (Actors[Index]->GetActorLabel() == Name || Actors[Index]->GetName() == Name)
        {
            return Index;
        }
    }
    return INDEX_NONE;
}

bool FromTransfer(const TSharedPtr<FJsonObject>& T, const TArray<AActor*>& Actors, int32 Slot, FSpec& Out, FString& Why, FString& Code)
{
    FBody& Craft = Out.System.Bodies[Slot];
    FTransfer Note;
    Note.Craft = Craft.Actor;
    Note.From = GetJsonStringField(T, TEXT("from"));
    Note.To = GetJsonStringField(T, TEXT("to"));
    Note.DepartSeconds = GetJsonNumberField(T, TEXT("departSeconds"), 0.0);
    Note.FlightSeconds = GetJsonNumberField(T, TEXT("flightSeconds"), 0.0);
    const int32 From = IndexOf(Actors, Note.From, Slot);
    const int32 To = IndexOf(Actors, Note.To, Slot);
    if (From == INDEX_NONE || To == INDEX_NONE || From == To || Note.FlightSeconds <= 0.0)
    {
        return Refuse(Why, Code, TEXT("A transfer's from and to name two other bodies listed before the craft (by label or object name), and flightSeconds is above 0."),
                      TEXT("INVALID_ARGUMENT"));
    }
    Note.From = Out.System.Bodies[From].Actor;
    Note.To = Out.System.Bodies[To].Actor;
    if (Craft.Parent != INDEX_NONE || Out.System.Bodies[From].Parent != Craft.Parent || Out.System.Bodies[To].Parent != Craft.Parent)
    {
        return Refuse(Why, Code, TEXT("A transfer runs about the centre between two bodies that orbit the centre; the craft names no parent."), TEXT("INVALID_ARGUMENT"));
    }
    const TV3<double> R1 = Positions(Out.System, Note.DepartSeconds)[From];
    const TV3<double> R2 = Positions(Out.System, Note.DepartSeconds + Note.FlightSeconds)[To];
    TV3<double> V1, V2;
    if (!Lambert(R1, R2, Note.FlightSeconds, Craft.ParentMu, GetJsonBoolField(T, TEXT("longWay"), false), V1, V2, Note.Iterations)
        || !ElementsFromState(R1, V1, Craft.ParentMu, Note.DepartSeconds, Craft.El))
    {
        return Refuse(Why, Code, FString::Printf(TEXT("No elliptic transfer from %s to %s in %g s (Lambert found none, or it is not bound)."), *Note.From, *Note.To, Note.FlightSeconds),
                    TEXT("NO_SOLUTION"));
    }
    Shape(Craft); // its arrays, for the arrival below
    TV3<double> Pos, Vel, FromPos, FromVel;
    StateAt(Out.System.Bodies[From], Note.DepartSeconds, FromPos, FromVel);
    Note.DeltaVCmS = Norm(V1 - FromVel);
    StateAt(Craft, Note.DepartSeconds + Note.FlightSeconds, Pos, Vel);
    Note.ArrivalMissCm = Norm(Pos - R2);
    Out.Transfers.Add(Note);
    return true;
}

/** Body's elements into Out.System.Bodies[Slot].El. */
bool ElementsOf(const TSharedPtr<FJsonObject>& Body, const TArray<AActor*>& Actors, int32 Slot, FSpec& Out, FString& Why, FString& Code)
{
    FBody& B = Out.System.Bodies[Slot];
    const TSharedPtr<FJsonObject>* Transfer = nullptr;
    if (Body->TryGetObjectField(TEXT("transfer"), Transfer) && Transfer && Transfer->IsValid())
    {
        return FromTransfer(*Transfer, Actors, Slot, Out, Why, Code);
    }
    if (GetJsonBoolField(Body, TEXT("fromPlacement"), false))
    {
        // a circular orbit through where the actor stands, prograde about +Z (its plane holds Z cross r)
        const FVector Parent = B.Parent == INDEX_NONE ? FVector(Out.System.CentreAt.X, Out.System.CentreAt.Y, Out.System.CentreAt.Z) : Actors[B.Parent]->GetActorLocation();
        const FVector R = Actors[Slot]->GetActorLocation() - Parent;
        FVector Along = FVector::CrossProduct(FVector::UpVector, R).GetSafeNormal();
        if (Along.IsNearlyZero())
        {
            Along = FVector::ForwardVector;
        }
        const FVector V = Along * FMath::Sqrt(B.ParentMu / R.Size());
        if (R.Size() <= 0.0 || !ElementsFromState({R.X, R.Y, R.Z}, {V.X, V.Y, V.Z}, B.ParentMu, 0.0, B.El))
        {
            return Refuse(Why, Code, FString::Printf(TEXT("'%s' stands on its parent's centre: no orbit runs through it."), *B.Actor), TEXT("INVALID_ARGUMENT"));
        }
        return true;
    }
    const double ParentRadius = B.Parent == INDEX_NONE ? Out.System.CentreRadiusCm : Out.System.Bodies[B.Parent].RadiusCm;
    double A = GetJsonNumberField(Body, TEXT("semiMajorAxisCm"), 0.0);
    double E = GetJsonNumberField(Body, TEXT("eccentricity"), 0.0);
    const double Peri = GetJsonNumberField(Body, TEXT("periapsisCm"), 0.0);
    const double Apo = GetJsonNumberField(Body, TEXT("apoapsisCm"), 0.0);
    const double Period = GetJsonNumberField(Body, TEXT("periodSeconds"), 0.0);
    const double Altitude = GetJsonNumberField(Body, TEXT("altitudeCm"), -1.0);
    if (Peri > 0.0 && Apo >= Peri)
    {
        A = 0.5 * (Peri + Apo); // the apses fix both: a = (rp + ra) / 2, e = (ra - rp) / (ra + rp)
        E = (Apo - Peri) / (Apo + Peri);
    }
    else if (Period > 0.0)
    {
        A = FMath::Pow(B.ParentMu * FMath::Square(Period / (2.0 * McpValidated::Pi)), 1.0 / 3.0); // Kepler's third law
    }
    else if (Altitude >= 0.0 && A <= 0.0)
    {
        A = ParentRadius + Altitude;
    }
    if (A <= 0.0 || E < 0.0 || E >= 1.0)
    {
        return Refuse(Why, Code, FString::Printf(TEXT("'%s' needs an elliptic orbit: semiMajorAxisCm, periodSeconds, periapsisCm with apoapsisCm, or altitudeCm, and 0 <= eccentricity < 1."), *B.Actor),
                    TEXT("INVALID_ARGUMENT"));
    }
    B.El.A = A;
    B.El.E = E;
    B.El.I = GetJsonNumberField(Body, TEXT("inclinationDeg"), 0.0) * Deg;
    B.El.Raan = GetJsonNumberField(Body, TEXT("raanDeg"), 0.0) * Deg;
    B.El.ArgP = GetJsonNumberField(Body, TEXT("argPeriapsisDeg"), 0.0) * Deg;
    B.El.M0 = Body->HasField(TEXT("meanAnomalyDeg")) ? GetJsonNumberField(Body, TEXT("meanAnomalyDeg"), 0.0) * Deg
                                                     : MeanFromTrue(GetJsonNumberField(Body, TEXT("trueAnomalyDeg"), 0.0), E);
    return true;
}
} // namespace

bool ReadOrbitOf(const TSharedPtr<FJsonObject>& Body, const TArray<AActor*>& Actors, int32 Slot, FSpec& Out, FString& Why, FString& Code)
{
    if (!ElementsOf(Body, Actors, Slot, Out, Why, Code))
    {
        return false;
    }
    Shape(Out.System.Bodies[Slot]);
    return true;
}
} // namespace McpOrbit
