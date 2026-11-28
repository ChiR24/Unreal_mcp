// Copyright (c) 2025 EngineWire Contributors
//
// The system a placed orbit director runs, read back from its variables (McpOrbitDirector.h).

#include "Orbits/McpOrbitDirector.h"

#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "GameFramework/Actor.h"

namespace McpOrbit
{
namespace
{
/** The angles of the axes P and Q (Axes' inverse); false when they are not orthonormal. */
bool AnglesOf(const TV3<double>& P, const TV3<double>& Q, FElements& El)
{
    if (FMath::Abs(Dot(P, P) - 1.0) > 1e-6 || FMath::Abs(Dot(Q, Q) - 1.0) > 1e-6 || FMath::Abs(Dot(P, Q)) > 1e-6)
    {
        return false;
    }
    const TV3<double> W = Cross(P, Q);
    El.I = FMath::Atan2(FMath::Sqrt(W.X * W.X + W.Y * W.Y), W.Z);
    if (FMath::Sin(El.I) > 1e-9)
    {
        El.Raan = FMath::Atan2(W.X, -W.Y);
        El.ArgP = FMath::Atan2(P.Z / FMath::Sin(El.I), P.X * FMath::Cos(El.Raan) + P.Y * FMath::Sin(El.Raan));
    }
    else
    {
        El.Raan = 0.0;
        El.ArgP = W.Z > 0.0 ? FMath::Atan2(P.Y, P.X) : FMath::Atan2(-P.Y, P.X);
    }
    TV3<double> P2, Q2;
    Axes(El, P2, Q2);
    return Norm(P2 - P) < 1e-6 && Norm(Q2 - Q) < 1e-6;
}
} // namespace

bool ReadDirector(const AActor& Director, FSystem& Out, FString& Why)
{
    const McpRecipeSteps::FVars V(*Director.GetClass(), &Director);
    const TArray<UObject*> Bodies = V.Objects(Vars::Bodies);
    TArray<int32> Parents;
    if (!V.Ints(Vars::Parent, Parents) || Parents.Num() != Bodies.Num() || Bodies.Num() == 0)
    {
        Why = FString::Printf(TEXT("%s holds no orbit system (no %s, or its arrays differ in length)."), *Director.GetActorLabel(), Vars::Bodies);
        return false;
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
    V.Scalar(Vars::TimeScale, Out.TimeScale);
    V.Scalar(Vars::CentreRadius, Out.CentreRadiusCm);
    V.Scalar(Vars::KeepOut, Out.KeepOutCm);
    for (int32 Index = 0; Index < Bodies.Num(); ++Index)
    {
        FBody B;
        const AActor* Actor = Cast<AActor>(Bodies[Index]);
        B.Actor = Actor ? Actor->GetActorLabel() : FString::Printf(TEXT("<empty slot %d>"), Index);
        B.Parent = Parents[Index];
        double N = 0.0, Bm = 0.0;
        TV3<double> P, Q;
        const bool bRead = V.Real(Vars::A, Index, B.El.A) && V.Real(Vars::E, Index, B.El.E) && V.Real(Vars::B, Index, Bm) && V.Real(Vars::N, Index, N)
            && V.Real(Vars::M0, Index, B.El.M0) && V.Real(Vars::Px, Index, P.X) && V.Real(Vars::Py, Index, P.Y) && V.Real(Vars::Pz, Index, P.Z)
            && V.Real(Vars::Qx, Index, Q.X) && V.Real(Vars::Qy, Index, Q.Y) && V.Real(Vars::Qz, Index, Q.Z);
        V.Real(Vars::Radii, Index, B.RadiusCm);
        if (!Actor || !bRead || B.El.A <= 0.0 || B.El.E < 0.0 || B.El.E >= 1.0 || N <= 0.0 || (B.Parent != INDEX_NONE && (B.Parent < 0 || B.Parent >= Index)))
        {
            Why = FString::Printf(TEXT("Body %d (%s) holds no valid orbit: an actor, 0 <= e < 1, a > 0, n > 0 and a parent listed before it."), Index, *B.Actor);
            return false;
        }
        if (FMath::Abs(Bm - B.El.A * FMath::Sqrt(1.0 - B.El.E * B.El.E)) > 1e-6 * B.El.A || !AnglesOf(P, Q, B.El))
        {
            Why = FString::Printf(TEXT("Body %d (%s): its semi-minor axis or its axes P and Q do not belong to one ellipse."), Index, *B.Actor);
            return false;
        }
        B.ParentMu = N * N * B.El.A * B.El.A * B.El.A; // Kepler's third law read backwards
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
