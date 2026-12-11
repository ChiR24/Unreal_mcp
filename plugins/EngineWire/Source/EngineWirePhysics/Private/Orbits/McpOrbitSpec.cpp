// Copyright (c) 2025 EngineWire Contributors
//
// compile_orbits' request read into a system (McpOrbitSpec.h): the centre and its pull, each body's orbit from the
// elements given (a semi-major axis, a period, the apses or an altitude), from where the actor stands now (a circular
// orbit through it), or as a Lambert transfer from one body to another, and parents ordered before their moons.

#include "Orbits/McpOrbitSpec.h"

#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"

namespace McpOrbit
{
namespace
{
TV3<double> V3(const FVector& V) { return {V.X, V.Y, V.Z}; }

double BoundingRadius(const AActor& Actor)
{
    FVector Origin, Extent;
    Actor.GetActorBounds(true, Origin, Extent);
    return Extent.Size();
}

/** The mu of a gravitating body: given, or surface gravity times its radius squared. */
double MuOf(const TSharedPtr<FJsonObject>& From, double RadiusCm)
{
    const double Mu = GetJsonNumberField(From, TEXT("mu"), 0.0);
    if (Mu > 0.0)
    {
        return Mu;
    }
    const double G = GetJsonNumberField(From, TEXT("surfaceGravity"), 0.0);
    return G > 0.0 ? G * RadiusCm * RadiusCm : 0.0;
}

} // namespace

bool ReadOrbitSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code)
{
    FSystem& S = Out.System;
    const FString CentreName = GetJsonStringField(Payload, TEXT("centre"));
    if (!CentreName.IsEmpty())
    {
        Out.Centre = FindActorByNameInWorldForMcp(&World, CentreName, false);
        if (!Out.Centre)
        {
            return Refuse(Why, Code, FString::Printf(TEXT("No centre actor '%s' in the level."), *CentreName), TEXT("ACTOR_NOT_FOUND"));
        }
        S.Centre = Out.Centre->GetActorLabel();
        S.CentreAt = V3(Out.Centre->GetActorLocation());
    }
    else
    {
        S.CentreAt = V3(ExtractVectorField(Payload, TEXT("centreLocation"), FVector::ZeroVector));
    }
    S.CentreRadiusCm = GetJsonNumberField(Payload, TEXT("centreRadiusCm"), Out.Centre ? BoundingRadius(*Out.Centre) / FMath::Sqrt(3.0) : 0.0);
    S.CentreMu = MuOf(Payload, S.CentreRadiusCm);
    S.KeepOutCm = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("keepOutCm"), 0.0));
    S.TimeScale = GetJsonNumberField(Payload, TEXT("timeScale"), 1.0);
    if (S.CentreMu <= 0.0 || S.TimeScale <= 0.0)
    {
        return Refuse(Why, Code, TEXT("The centre needs mu (cm^3/s^2), or surfaceGravity with a centre radius, and timeScale must be above 0."), TEXT("INVALID_ARGUMENT"));
    }
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload->TryGetArrayField(TEXT("bodies"), Rows) || Rows->Num() == 0 || Rows->Num() > 32)
    {
        return Refuse(Why, Code, TEXT("bodies must list 1 to 32 bodies."), TEXT("INVALID_ARGUMENT"));
    }
    // read every row first, then order parents before moons
    TArray<TSharedPtr<FJsonObject>> Specs;
    TArray<FString> Names;
    for (const TSharedPtr<FJsonValue>& Row : *Rows)
    {
        const TSharedPtr<FJsonObject> Body = Row.IsValid() ? Row->AsObject() : nullptr;
        const FString Name = Body ? GetJsonStringField(Body, TEXT("actor")) : FString();
        AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name, false);
        if (!Actor)
        {
            return Refuse(Why, Code, FString::Printf(TEXT("No body actor '%s' in the level."), *Name), TEXT("ACTOR_NOT_FOUND"));
        }
        if (Actor == Out.Centre || Out.Actors.Contains(Actor))
        {
            return Refuse(Why, Code, FString::Printf(TEXT("'%s' is listed twice, or is the centre."), *Name), TEXT("INVALID_ARGUMENT"));
        }
        Specs.Add(Body);
        Names.Add(Actor->GetActorLabel());
        Out.Actors.Add(Actor);
    }
    TArray<int32> Order;
    TArray<int32> State; // 0 unvisited, 1 on the path, 2 placed
    State.SetNumZeroed(Specs.Num());
    TFunction<bool(int32)> Visit = [&](int32 Index) -> bool {
        if (State[Index] == 2)
        {
            return true;
        }
        if (State[Index] == 1)
        {
            return false;
        }
        State[Index] = 1;
        const FString ParentName = GetJsonStringField(Specs[Index], TEXT("parent"));
        if (!ParentName.IsEmpty())
        {
            const int32 Parent = Out.Actors.IndexOfByPredicate([&ParentName](const AActor* A) { return A->GetActorLabel() == ParentName || A->GetName() == ParentName; });
            if (Parent == INDEX_NONE || !Visit(Parent))
            {
                return false;
            }
        }
        State[Index] = 2;
        Order.Add(Index);
        return true;
    };
    for (int32 Index = 0; Index < Specs.Num(); ++Index)
    {
        if (!Visit(Index))
        {
            return Refuse(Why, Code, TEXT("Each parent must be another listed body, with no body its own ancestor."), TEXT("INVALID_ARGUMENT"));
        }
    }
    TArray<AActor*> Sorted;
    for (const int32 Index : Order)
    {
        Sorted.Add(Out.Actors[Index]);
    }
    for (int32 Slot = 0; Slot < Order.Num(); ++Slot)
    {
        const TSharedPtr<FJsonObject>& Body = Specs[Order[Slot]];
        FBody B;
        B.Actor = Names[Order[Slot]];
        B.RadiusCm = GetJsonNumberField(Body, TEXT("radiusCm"), BoundingRadius(*Sorted[Slot]));
        B.Mu = MuOf(Body, B.RadiusCm);
        const FString ParentName = GetJsonStringField(Body, TEXT("parent"));
        B.Parent = ParentName.IsEmpty() ? INDEX_NONE : S.Bodies.IndexOfByPredicate([&ParentName](const FBody& Each) { return Each.Actor == ParentName; });
        if (!ParentName.IsEmpty() && B.Parent == INDEX_NONE)
        {
            B.Parent = Sorted.IndexOfByPredicate([&ParentName](const AActor* A) { return A->GetName() == ParentName; });
        }
        B.ParentMu = B.Parent == INDEX_NONE ? S.CentreMu : S.Bodies[B.Parent].Mu;
        if (B.ParentMu <= 0.0)
        {
            return Refuse(Why, Code, FString::Printf(TEXT("'%s' orbits '%s', which has no mu (give it mu or surfaceGravity)."), *B.Actor, *ParentName), TEXT("INVALID_ARGUMENT"));
        }
        S.Bodies.Add(B);
        if (!ReadOrbitOf(Body, Sorted, Slot, Out, Why, Code))
        {
            return false;
        }
    }
    Out.Actors = Sorted;
    return true;
}
} // namespace McpOrbit
