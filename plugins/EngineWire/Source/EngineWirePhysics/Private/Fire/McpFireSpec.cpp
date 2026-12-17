// Copyright (c) 2025 EngineWire Contributors
//
// What a fire call asks for (McpFire.h): the region (centre, size, cell size), cut into cells whose ground is found by
// the level's own visibility traces straight down around the centre's height (McpFireGround.cpp); each cell's fuel is
// the model given for the actor it lies on (0 for not burnable, as a road or a rock), else the default fuel model; the
// weather box, each axis a number or a [low, high] range; ignitions and watched points, each the cell under it.

#include "Fire/McpFire.h"

#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"

namespace McpFire
{
namespace
{
constexpr int32 MaxWatch = 8;

/** Axis A of the box from Payload's Name: a number or [low, high], times Scale, inside [Least, Most]. */
bool ReadAxis(const TSharedPtr<FJsonObject>& Payload, int32 A, double Scale, double Least, double Most, FWeatherBox& Box, FString& Why)
{
    const FString Name = AxisName(A);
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
        Why = FString::Printf(TEXT("%s takes a number or [low, high] with low <= high."), *Name);
        return false;
    }
    if (Lo < Least || Hi > Most)
    {
        Why = FString::Printf(TEXT("%s must lie in [%g, %g]."), *Name, Least, Most);
        return false;
    }
    Box.Lo[A] = Lo * Scale, Box.Hi[A] = Hi * Scale;
    return true;
}

/** The cells under Payload's Field points; false with Why when one is outside the grid or not burnable. */
bool ReadCells(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, const FGrid& G, TArray<int32>& Out, FString& Why)
{
    const TArray<TSharedPtr<FJsonValue>>* Points = nullptr;
    if (!Payload->TryGetArrayField(Field, Points))
    {
        return true;
    }
    for (const TSharedPtr<FJsonValue>& Each : *Points)
    {
        const FVector P = ReadJsonVector(Each, FVector(NAN, NAN, 0.0));
        const int32 C = FMath::IsNaN(P.X) ? -1 : G.CellAt(P.X, P.Y);
        if (C < 0 || G.Fuel[C] < 0)
        {
            Why = FString::Printf(TEXT("%s: (%g, %g) is %s."), Field, P.X, P.Y,
                                  C < 0 ? TEXT("outside the region") : FMath::IsNaN(G.Z[C]) ? TEXT("over no ground the traces met") : TEXT("on no burnable fuel"));
            return false;
        }
        Out.AddUnique(C);
    }
    return true;
}
} // namespace

bool SizeGrid(const FVector& Centre, const FVector& Size, double CellCm, FGrid& G, FString& Why)
{
    if (!FMath::IsFinite(CellCm) || CellCm < MinCellCm || CellCm > MaxCellCm)
    {
        Why = FString::Printf(TEXT("cellCm must lie in [%g, %g], not %g."), MinCellCm, MaxCellCm, CellCm);
        return false;
    }
    if (!FMath::IsFinite(Centre.X) || !FMath::IsFinite(Centre.Y) || !FMath::IsFinite(Centre.Z) || !FMath::IsFinite(Size.X) || !FMath::IsFinite(Size.Y) || !(Size.X > 0.0) || !(Size.Y > 0.0))
    {
        Why = TEXT("center must be finite and sizeCm's x and y finite sizes above 0.");
        return false;
    }
    // counted as doubles: a count past int32 (65536 a side squares to 2^32, 0 in int32) never reaches an integer
    const double Sx = FMath::Max(2.0, FMath::RoundToDouble(Size.X / CellCm) + 1.0), Sy = FMath::Max(2.0, FMath::RoundToDouble(Size.Y / CellCm) + 1.0);
    if (Sx * Sy > MaxCells)
    {
        Why = FString::Printf(TEXT("sizeCm %.10g by %.10g at cellCm %g makes %.0f by %.0f cells; at most %d in all (each side at least 2): use a larger cellCm or a smaller sizeCm."),
                              Size.X, Size.Y, CellCm, Sx, Sy, MaxCells);
        return false;
    }
    G.CellCm = CellCm, G.Nx = static_cast<int32>(Sx), G.Ny = static_cast<int32>(Sy);
    G.Origin = FVector(Centre.X - 0.5 * (G.Nx - 1) * G.CellCm, Centre.Y - 0.5 * (G.Ny - 1) * G.CellCm, Centre.Z);
    return true;
}

bool ReadSpec(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const TArray<const AActor*>& Ignore, FSpec& Out, FString& Why, FString& Code)
{
    Code = TEXT("INVALID_ARGUMENT");
    FGrid& G = Out.Grid;
    const FVector Centre = ExtractVectorField(Payload, TEXT("center"), FVector::ZeroVector);
    const FVector Size = ExtractVectorField(Payload, TEXT("sizeCm"), FVector(4000.0, 4000.0, 0.0));
    if (!SizeGrid(Centre, Size, GetJsonNumberField(Payload, TEXT("cellCm"), 100.0), G, Why))
    {
        return false;
    }
    G.MaxSlope = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxSlope"), 1.0), 0.05, 10.0);
    // fuel models: the default and those named per actor
    const int32 Default = GetJsonIntField(Payload, TEXT("fuelModel"), 1);
    TMap<const AActor*, int32> ByActor;
    const TArray<TSharedPtr<FJsonValue>>* Fuels = nullptr;
    if (Payload->TryGetArrayField(TEXT("fuels"), Fuels))
    {
        for (const TSharedPtr<FJsonValue>& Each : *Fuels)
        {
            const TSharedPtr<FJsonObject>* Row = nullptr;
            const FString Name = Each->TryGetObject(Row) ? GetJsonStringField(*Row, TEXT("actorName")) : FString();
            AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name, false);
            if (!Actor)
            {
                Why = FString::Printf(TEXT("fuels: no actor %s in the editor level."), *Name), Code = TEXT("ACTOR_NOT_FOUND");
                return false;
            }
            ByActor.Add(Actor, GetJsonIntField(*Row, TEXT("fuelModel"), Default));
        }
    }
    TMap<int32, int32> Slots;
    auto SlotOf = [&G, &Slots](int32 Number) {
        if (const int32* Found = Slots.Find(Number))
        {
            return *Found;
        }
        FFuelBed Bed;
        const int32 Slot = FuelBed(Number, Bed) ? G.Beds.Add(Bed) : -1;
        return Slots.Add(Number, Slot);
    };
    FFuelBed Check;
    TArray<int32> Numbers = {Default};
    for (const TPair<const AActor*, int32>& Each : ByActor)
    {
        Numbers.Add(Each.Value);
    }
    for (const int32 Number : Numbers)
    {
        if (Number != 0 && !FuelBed(Number, Check))
        {
            Why = FString::Printf(TEXT("fuel model %d is not one of the 13 Anderson models (1 to 13, or 0 for not burnable)."), Number);
            return false;
        }
    }
    // the ground, by the level's own traces around the centre's height
    TArray<int32> Number;
    TraceGround(World, Ignore, ByActor, Default, G, Number, Out.Unmapped, Out.Hidden);
    G.Fuel.Init(-1, G.Num());
    bool bGround = false;
    for (int32 C = 0; C < G.Num(); ++C)
    {
        bGround |= Number[C] >= 0;
        G.Fuel[C] = Number[C] > 0 ? SlotOf(Number[C]) : -1;
    }
    if (!bGround)
    {
        Why = FString::Printf(TEXT("No ground under the region: no cell's trace straight down from z = %g to %g cm (center.z, %g, give or take %g) met anything%s. "
                                   "Give center.z near the ground's height."),
                              Centre.Z + TraceSpanCm, Centre.Z - TraceSpanCm, Centre.Z, TraceSpanCm, Out.Hidden > 0 ? TEXT(" this caller may see") : TEXT(""));
        return false;
    }
    Connect(G);
    // the weather box
    if (!ReadAxis(Payload, AxisM1, 0.01, 1.0, 60.0, Out.Box, Why) || !ReadAxis(Payload, AxisM10, 0.01, 1.0, 60.0, Out.Box, Why)
        || !ReadAxis(Payload, AxisM100, 0.01, 1.0, 60.0, Out.Box, Why) || !ReadAxis(Payload, AxisHerb, 0.01, 30.0, 300.0, Out.Box, Why)
        || !ReadAxis(Payload, AxisWoody, 0.01, 30.0, 300.0, Out.Box, Why) || !ReadAxis(Payload, AxisWind, 1.0, 0.0, 40.0, Out.Box, Why)
        || !ReadAxis(Payload, AxisToward, 1.0, -720.0, 720.0, Out.Box, Why))
    {
        return false;
    }
    if (Out.Box.Hi[AxisToward] - Out.Box.Lo[AxisToward] > 360.0)
    {
        Why = TEXT("windTowardDeg spans more than a full turn.");
        return false;
    }
    if (!ReadCells(Payload, TEXT("ignitions"), G, G.Ignitions, Why) || !ReadCells(Payload, TEXT("watch"), G, Out.Watch, Why))
    {
        return false;
    }
    if (G.Ignitions.Num() == 0)
    {
        const int32 Middle = G.CellAt(Centre.X, Centre.Y);
        if (Middle < 0 || G.Fuel[Middle] < 0)
        {
            Why = FString::Printf(TEXT("No ignitions given, and the region's centre is %s."), Middle >= 0 && FMath::IsNaN(G.Z[Middle]) ? TEXT("over no ground the traces met") : TEXT("on no burnable fuel"));
            return false;
        }
        G.Ignitions.Add(Middle);
    }
    // no watch given: the burnable cells four fifths of the way to each side from the first ignition
    if (Out.Watch.Num() == 0)
    {
        const FVector From = G.Centre(G.Ignitions[0]);
        for (const FVector2D Side : {FVector2D(1, 0), FVector2D(0, 1), FVector2D(-1, 0), FVector2D(0, -1)})
        {
            const double Reach = 0.4 * (Side.X != 0.0 ? (G.Nx - 1) : (G.Ny - 1)) * G.CellCm;
            const int32 C = G.CellAt(FMath::Clamp(From.X + Side.X * Reach, G.Origin.X, G.Origin.X + (G.Nx - 1) * G.CellCm), FMath::Clamp(From.Y + Side.Y * Reach, G.Origin.Y, G.Origin.Y + (G.Ny - 1) * G.CellCm));
            if (C >= 0 && G.Fuel[C] >= 0 && !G.Ignitions.Contains(C))
            {
                Out.Watch.AddUnique(C);
            }
        }
    }
    if (Out.Watch.Num() > MaxWatch)
    {
        Why = FString::Printf(TEXT("watch: at most %d points."), MaxWatch);
        return false;
    }
    Out.MaxBoxes = FMath::Clamp(GetJsonIntField(Payload, TEXT("maxBoxes"), 32), 1, 256);
    Out.MaxSamples = FMath::Clamp(GetJsonIntField(Payload, TEXT("samples"), 64), 1, 512);
    Out.Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("tolerance"), 0.02), 1e-4, 1.0);
    Out.BudgetMs = FMath::Clamp(GetJsonIntField(Payload, TEXT("budgetMs"), 30000), 1000, 300000);
    Code.Reset();
    return true;
}
} // namespace McpFire
