// Copyright (c) 2025 EngineWire Contributors
//
// The system a placed orbit director runs, read back from its variables, and the director a read means (McpOrbitDirector.h).

#include "Orbits/McpOrbitDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Engine/Blueprint.h"
#include "EngineUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"
#include "McpPhysicsDirector.h"

namespace McpOrbit
{
namespace
{
/** How far the stored arrays may be from one Kepler ellipse: the rounding of the compile's own arithmetic, far below
 *  any edit by hand (the details panel shows fewer digits). */
constexpr double ReadTolerance = 1e-12;

/** The angles of the orthonormal axes P and Q (Axes' inverse), well conditioned near the reference plane too: the node
 *  from the normal W = P x Q, the argument of periapsis from P's components along the node and 90 degrees ahead. */
void AnglesOf(const TV3<double>& P, const TV3<double>& Q, FElements& El)
{
    const TV3<double> W = Cross(P, Q);
    const double Across = FMath::Sqrt(W.X * W.X + W.Y * W.Y);
    El.I = FMath::Atan2(Across, W.Z);
    El.Raan = Across > 1e-15 ? FMath::Atan2(W.X, -W.Y) : 0.0;
    const TV3<double> Node = {FMath::Cos(El.Raan), FMath::Sin(El.Raan), 0.0};
    El.ArgP = FMath::Atan2(Dot(P, Cross(W, Node)), Dot(P, Node));
}

bool ReadFinite(std::initializer_list<double> Values)
{
    for (const double Value : Values)
    {
        if (!FMath::IsFinite(Value))
        {
            return false;
        }
    }
    return true;
}

bool ReadFail(FString& Why, const FString& Message)
{
    Why = Message;
    return false;
}
} // namespace

bool IsOrbitDirector(const UClass& Class)
{
    return CastField<FArrayProperty>(Class.FindPropertyByName(Vars::Bodies)) && CastField<FArrayProperty>(Class.FindPropertyByName(Vars::Parent))
        && CastField<FArrayProperty>(Class.FindPropertyByName(Vars::A));
}

AActor* FindDirector(UWorld& World, const FString& BlueprintPath, const FString& Name, FString& Why, FString& Code)
{
    if (!BlueprintPath.IsEmpty())
    {
        const UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(BlueprintPath, false, Role, Why, Code);
        if (Blueprint && !Blueprint->GeneratedClass)
        {
            Why = FString::Printf(TEXT("%s is not compiled: no orbit director of it is placed."), *BlueprintPath);
            Code = TEXT("ACTOR_NOT_FOUND");
            return nullptr;
        }
        return Blueprint ? McpPhysicsDirector::Find(World, Blueprint->GeneratedClass, Name, Role, Why, Code) : nullptr;
    }
    TArray<AActor*> Seen;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (IsValid(*It) && IsOrbitDirector(*It->GetClass()) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It)
            && (Name.IsEmpty() || It->GetActorLabel().Equals(Name, ESearchCase::IgnoreCase) || It->GetName().Equals(Name, ESearchCase::IgnoreCase)))
        {
            Seen.Add(*It);
        }
    }
    if (Seen.Num() == 1)
    {
        return Seen[0];
    }
    TArray<FString> Labels;
    for (const AActor* Each : Seen)
    {
        Labels.Add(Each->GetActorLabel());
    }
    Why = Seen.IsEmpty() ? FString::Printf(TEXT("No placed %s%s in the level."), Role, Name.IsEmpty() ? TEXT("") : *(TEXT(" named ") + Name))
                         : FString::Printf(TEXT("%d %ss are placed (%s): name one with actorName."), Seen.Num(), Role, *FString::Join(Labels, TEXT(", ")));
    Code = Seen.IsEmpty() ? TEXT("ACTOR_NOT_FOUND") : TEXT("AMBIGUOUS_DIRECTOR");
    return nullptr;
}

bool ReadDirector(const AActor& Director, FSystem& Out, FString& Why)
{
    const McpRecipeSteps::FVars V(*Director.GetClass(), &Director);
    const TArray<UObject*> Bodies = V.Objects(Vars::Bodies);
    TArray<int32> Parents;
    if (!V.Ints(Vars::Parent, Parents) || Parents.Num() != Bodies.Num() || Bodies.Num() == 0)
    {
        return ReadFail(Why, FString::Printf(TEXT("%s holds no orbit system (no %s, or its arrays differ in length)."), *Director.GetActorLabel(), Vars::Bodies));
    }
    UObject* Centre = nullptr;
    if (const FObjectPropertyBase* Prop = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Vars::Centre)))
    {
        Centre = Prop->GetObjectPropertyValue_InContainer(&Director);
    }
    if (const AActor* CentreActor = Cast<AActor>(Centre))
    {
        Out.Centre = CentreActor->GetActorLabel();
    }
    if (const FStructProperty* At = CastField<FStructProperty>(Director.GetClass()->FindPropertyByName(Vars::CentreAt)))
    {
        const FVector Value = *At->ContainerPtrToValuePtr<FVector>(&Director);
        Out.CentreAt = {Value.X, Value.Y, Value.Z};
    }
    if (!V.Scalar(Vars::TimeScale, Out.TimeScale) || !V.Scalar(Vars::CentreRadius, Out.CentreRadiusCm) || !V.Scalar(Vars::KeepOut, Out.KeepOutCm)
        || !ReadFinite({Out.TimeScale, Out.CentreRadiusCm, Out.KeepOutCm, Out.CentreAt.X, Out.CentreAt.Y, Out.CentreAt.Z}) || Out.TimeScale <= 0.0
        || Out.CentreRadiusCm < 0.0 || Out.KeepOutCm < 0.0)
    {
        return ReadFail(Why, FString::Printf(TEXT("%s's %s must be above 0, and its %s, %s and %s finite and not negative (a paused clock is no orbit to prove)."),
                                             *Director.GetActorLabel(), Vars::TimeScale, Vars::CentreRadius, Vars::KeepOut, Vars::CentreAt));
    }
    for (int32 Index = 0; Index < Bodies.Num(); ++Index)
    {
        FBody B;
        const AActor* Actor = Cast<AActor>(Bodies[Index]);
        B.Actor = Actor ? Actor->GetActorLabel() : FString::Printf(TEXT("<empty slot %d>"), Index);
        B.Parent = Parents[Index];
        const bool bRead = V.Real(Vars::A, Index, B.El.A) && V.Real(Vars::E, Index, B.El.E) && V.Real(Vars::B, Index, B.B) && V.Real(Vars::N, Index, B.N)
            && V.Real(Vars::M0, Index, B.El.M0) && V.Real(Vars::Px, Index, B.P.X) && V.Real(Vars::Py, Index, B.P.Y) && V.Real(Vars::Pz, Index, B.P.Z)
            && V.Real(Vars::Qx, Index, B.Q.X) && V.Real(Vars::Qy, Index, B.Q.Y) && V.Real(Vars::Qz, Index, B.Q.Z) && V.Real(Vars::Radii, Index, B.RadiusCm);
        if (!Actor || !bRead || !ReadFinite({B.El.A, B.El.E, B.B, B.N, B.El.M0, B.P.X, B.P.Y, B.P.Z, B.Q.X, B.Q.Y, B.Q.Z, B.RadiusCm}) || B.El.A <= 0.0
            || B.El.E < 0.0 || B.El.E >= 1.0 || B.N <= 0.0 || B.RadiusCm < 0.0 || (B.Parent != INDEX_NONE && (B.Parent < 0 || B.Parent >= Index)))
        {
            return ReadFail(Why, FString::Printf(TEXT("Body %d (%s) holds no valid orbit: an actor, finite values, 0 <= e < 1, a > 0, n > 0, a radius and a parent listed before it."),
                                                 Index, *B.Actor));
        }
        // what the game runs must be one Kepler ellipse to rounding: orthonormal axes and b = a sqrt(1 - e^2)
        if (FMath::Abs(Dot(B.P, B.P) - 1.0) > ReadTolerance || FMath::Abs(Dot(B.Q, B.Q) - 1.0) > ReadTolerance || FMath::Abs(Dot(B.P, B.Q)) > ReadTolerance
            || FMath::Abs(B.B - B.El.A * FMath::Sqrt(1.0 - B.El.E * B.El.E)) > ReadTolerance * B.El.A)
        {
            return ReadFail(Why, FString::Printf(TEXT("Body %d (%s): its axes P and Q are not orthonormal, or its b is not a sqrt(1 - e^2), to rounding (the "
                                                      "director's arrays were edited by hand): compile the orbits again."),
                                                 Index, *B.Actor));
        }
        AnglesOf(B.P, B.Q, B.El);
        B.ParentMu = B.N * B.N * B.El.A * B.El.A * B.El.A; // Kepler's third law read backwards
        Out.Bodies.Add(B);
    }
    // a parent's own mu is what its moons' motion says; the centre's, what its direct bodies' says
    for (const FBody& B : Out.Bodies)
    {
        if (B.Parent == INDEX_NONE)
        {
            Out.CentreMu = B.ParentMu;
        }
        else
        {
            Out.Bodies[B.Parent].Mu = B.ParentMu;
        }
    }
    return true;
}
} // namespace McpOrbit
