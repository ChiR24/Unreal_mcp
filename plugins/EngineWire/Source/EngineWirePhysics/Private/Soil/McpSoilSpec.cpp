// Copyright (c) 2025 EngineWire Contributors
//
// The call read (McpSoil.h): the ground actor whose top is the soil (its footprint the heightfield's), the soil (one of
// Wong's by name, its values overridable, each a number or a [low, high] range, or spread around the named values by a
// fraction), and the bodies on it, each a plate (its footprint and the least side of it) or a wheel (radius from its
// height, width and axle from its narrower side in plan), their mass their own or given, and each actor listed once.

#include "Soil/McpSoil.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"

namespace McpSoil
{
namespace
{
bool SoilRange(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Name, double Least, double Most, FInterval& Out, FString& Why)
{
    const TSharedPtr<FJsonValue> V = Payload->TryGetField(Name);
    if (!V.IsValid())
    {
        return true;
    }
    double Lo = 0.0, Hi = 0.0;
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (V->TryGetNumber(Lo))
    {
        Hi = Lo;
    }
    else if (!V->TryGetArray(Pair) || Pair->Num() != 2 || !(*Pair)[0]->TryGetNumber(Lo) || !(*Pair)[1]->TryGetNumber(Hi) || Hi < Lo)
    {
        Why = FString::Printf(TEXT("%s takes a number or [low, high] with low <= high."), Name);
        return false;
    }
    if (Lo < Least || Hi > Most)
    {
        Why = FString::Printf(TEXT("%s must lie in [%g, %g]."), Name, Least, Most);
        return false;
    }
    Out = FInterval(Lo, Hi);
    return true;
}

bool SoilBody(UWorld& World, const TSharedPtr<FJsonObject>& Row, const FSpec& Spec, FBody& Out, FString& Why)
{
    Out.Name = GetJsonStringField(Row, TEXT("actorName"));
    Out.Actor = Out.Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Out.Name, true);
    UPrimitiveComponent* Prim = Out.Actor ? Cast<UPrimitiveComponent>(Out.Actor->GetRootComponent()) : nullptr;
    if (!Prim)
    {
        Why = FString::Printf(TEXT("bodies: '%s' is not an actor in the level with a mesh at its root."), *Out.Name);
        return false;
    }
    const FString Shape = GetJsonStringField(Row, TEXT("shape"), TEXT("plate"));
    if (Shape != TEXT("plate") && Shape != TEXT("wheel"))
    {
        Why = TEXT("bodies: shape is plate or wheel.");
        return false;
    }
    Out.Shape = Shape == TEXT("wheel") ? EShape::Wheel : EShape::Plate;
    FVector Origin, Extent;
    Out.Actor->GetActorBounds(true, Origin, Extent);
    Out.Start = Out.Actor->GetActorLocation();
    Out.LowCm = Out.Start.Z - (Origin.Z - Extent.Z);
    Out.Half = FVector2D(Extent.X, Extent.Y);
    Out.RadiusCm = Extent.Z;
    Out.WidthCm = 2.0 * FMath::Min(Extent.X, Extent.Y);
    Out.Axle = Extent.X <= Extent.Y ? FVector2D(1.0, 0.0) : FVector2D(0.0, 1.0);
    Out.MassKg = GetJsonNumberField(Row, TEXT("massKg"), Prim->CalculateMass());
    Out.SurfaceZ = Spec.Top;
    const FVector2D Max = Spec.Min + FVector2D(Spec.Nx, Spec.Ny) * Spec.CellCm;
    if (Out.MassKg <= 0.0 || Extent.GetMin() <= 0.0 || Origin.X < Spec.Min.X || Origin.Y < Spec.Min.Y || Origin.X > Max.X || Origin.Y > Max.Y)
    {
        Why = FString::Printf(TEXT("bodies: '%s' needs a mass, a size and to stand over the ground."), *Out.Name);
        return false;
    }
    if (Origin.Z - Extent.Z < Spec.Top - 1.0)
    {
        Why = FString::Printf(TEXT("bodies: '%s' already reaches below the soil's top; place it on or above it."), *Out.Name);
        return false;
    }
    return true;
}
} // namespace

bool SoilGrid(const FVector2D& SizeCm, double CellCm, int32& Nx, int32& Ny, FString& Why)
{
    // counted as doubles: a ground kilometres wide at fine cells makes a count past any int32 (and NaN fails the test)
    const double X = FMath::CeilToDouble(SizeCm.X / CellCm), Y = FMath::CeilToDouble(SizeCm.Y / CellCm);
    if (!(X >= 1.0 && Y >= 1.0 && X * Y <= MaxCells))
    {
        Why = FString::Printf(TEXT("The ground makes %.0f x %.0f cells of %g cm; at least one each way and at most %d in all: give a larger cellCm."), X, Y, CellCm, MaxCells);
        return false;
    }
    Nx = static_cast<int32>(X), Ny = static_cast<int32>(Y);
    return true;
}

bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FSpec& Out, FString& Why, FString& Code)
{
    Code = TEXT("INVALID_ARGUMENT");
    const FString GroundName = GetJsonStringField(Payload, TEXT("ground"));
    Out.Ground = GroundName.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, GroundName, true);
    if (!Out.Ground)
    {
        Why = FString::Printf(TEXT("ground: '%s' is not an actor in the level."), *GroundName), Code = TEXT("ACTOR_NOT_FOUND");
        return false;
    }
    FVector Origin, Extent;
    Out.Ground->GetActorBounds(true, Origin, Extent);
    Out.Top = Origin.Z + Extent.Z, Out.Min = FVector2D(Origin.X - Extent.X, Origin.Y - Extent.Y);
    Out.CellCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("cellCm"), 25.0), 2.0, 500.0);
    if (!SoilGrid(FVector2D(2.0 * Extent.X, 2.0 * Extent.Y), Out.CellCm, Out.Nx, Out.Ny, Why))
    {
        return false;
    }
    Out.DepthCm = FMath::Clamp(GetJsonNumberField(Payload, TEXT("depthCm"), 100.0), 1.0, 2000.0);
    Out.Samples = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("samples"), 64.0)), 1, 512);
    Out.Gravity = FMath::Abs(World.GetGravityZ());
    // the soil: by name, spread, then each value given
    const FString Name = GetJsonStringField(Payload, TEXT("soil"), TEXT("snow_us"));
    if (!NamedSoil(Name, Out.Soil))
    {
        Why = FString::Printf(TEXT("soil: '%s' is not one of %s."), *Name, *FString::Join(SoilNames(), TEXT(", ")));
        return false;
    }
    const double Spread = FMath::Clamp(GetJsonNumberField(Payload, TEXT("soilSpread"), 0.0), 0.0, 0.9);
    for (FInterval* V : {&Out.Soil.Kc, &Out.Soil.Kphi, &Out.Soil.N})
    {
        *V = FInterval(V->Lo * (1.0 - Spread), V->Hi * (1.0 + Spread));
    }
    if (!SoilRange(Payload, TEXT("kc"), 0.0, 1e5, Out.Soil.Kc, Why) || !SoilRange(Payload, TEXT("kphi"), 0.0, 1e6, Out.Soil.Kphi, Why) ||
        !SoilRange(Payload, TEXT("n"), 0.05, 3.0, Out.Soil.N, Why))
    {
        return false;
    }
    // A value given in place of the named soil's: the name says which, so a report never names a soil it did not use.
    TArray<FString> Given;
    for (const TCHAR* Key : {TEXT("kc"), TEXT("kphi"), TEXT("n")})
    {
        if (Payload->HasField(Key))
        {
            Given.Add(Key);
        }
    }
    if (Given.Num() == 3 && !Payload->HasField(TEXT("soil")))
    {
        Out.Soil.Name = TEXT("given");
    }
    else if (Given.Num() > 0)
    {
        Out.Soil.Name += FString::Printf(TEXT(" with %s given"), *FString::Join(Given, TEXT(", ")));
    }
    if (Out.Soil.Kc.Lo + Out.Soil.Kphi.Lo <= 0.0)
    {
        Why = TEXT("kc and kphi cannot both reach 0.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Payload->TryGetArrayField(TEXT("bodies"), Rows) || Rows->Num() < 1 || Rows->Num() > 8)
    {
        Why = TEXT("bodies takes 1 to 8 rows {actorName, shape (plate or wheel), massKg}.");
        return false;
    }
    for (const TSharedPtr<FJsonValue>& Row : *Rows)
    {
        FBody B;
        if (Row->Type != EJson::Object || !SoilBody(World, Row->AsObject(), Out, B, Why))
        {
            Code = Why.Contains(TEXT("not an actor")) ? TEXT("ACTOR_NOT_FOUND") : TEXT("INVALID_ARGUMENT");
            Why = Why.IsEmpty() ? TEXT("bodies: each row is an object.") : Why;
            return false;
        }
        // one actor in two rows (by label and by object name too) would be pushed twice, each row bearing its whole weight
        const int32 Same = Out.Bodies.IndexOfByPredicate([&B](const FBody& Each) { return Each.Actor == B.Actor; });
        if (Same != INDEX_NONE)
        {
            Why = FString::Printf(TEXT("bodies: '%s' is listed twice (rows %d and %d name the same actor); list each body once."), *B.Actor->GetActorLabel(), Same, Out.Bodies.Num());
            return false;
        }
        Out.Bodies.Add(B);
    }
    return true;
}
} // namespace McpSoil
