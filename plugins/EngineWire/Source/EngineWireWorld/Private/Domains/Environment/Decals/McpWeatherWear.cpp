// Copyright (c) 2025 EngineWire Contributors
//
// Wear laid as a map (McpWeathering.h): the traced cells of each face plane gridded and zoned by the collapse, and
// audit_decals' wear rule, which reads the same cells back from the decals as they stand.

#include "Domains/Environment/Decals/McpWeathering.h"

#include "Components/DecalComponent.h"
#include "Engine/DecalActor.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Materials/MaterialInterface.h"

namespace McpWeathering
{
namespace
{
constexpr int32 MaxLaid = 1000;
constexpr int32 MaxPlaneCells = 256 * 256;

FIntVector4 Decode(uint64 Key)
{
    const auto Coordinate = [Key](int32 Shift) { return static_cast<int32>((Key >> Shift) & ((uint64(1) << 20) - 1)) - (1 << 19); };
    return FIntVector4(Coordinate(43), Coordinate(23), Coordinate(3), static_cast<int32>(Key & 7));
}

// The two in-plane axes of a face's axis.
void PlaneAxes(int32 Axis, int32& U, int32& V)
{
    U = Axis == 0 ? 1 : 0;
    V = Axis == 2 ? 1 : 2;
}
} // namespace

FIntVector4 CellOf(const FVector& Position, const FVector& Normal, double CellCm)
{
    FBins Bins;
    Bins.CellCm = CellCm;
    return Decode(Bins.Key(Position, Normal));
}

bool ReadWear(const TSharedPtr<FJsonObject>& Payload, FWearSpec& Out, bool& bAsked, FString& OutWhy)
{
    const TSharedPtr<FJsonObject>* Wear = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Layers = nullptr;
    bAsked = Payload->TryGetObjectField(TEXT("wear"), Wear) && Wear;
    if (!bAsked)
    {
        return false;
    }
    if (!Payload->TryGetArrayField(TEXT("layers"), Layers) || !Layers || Layers->Num() < 1 || Layers->Num() > 8)
    {
        OutWhy = TEXT("wear needs layers, 1-8 {name, materialPath, agent}.");
        return false;
    }
    Out.CellCm = FMath::Clamp(GetJsonNumberField(*Wear, TEXT("cellCm"), 150.0), 10.0, 2000.0);
    Out.Zones.CellCm = Out.CellCm;
    Out.Zones.Seed = GetJsonIntField(*Wear, TEXT("seed"), 1);
    Out.Zones.MaxBacktracks = FMath::Clamp(GetJsonIntField(*Wear, TEXT("maxBacktracks"), 2000), 0, 100000);
    for (int32 Index = 0; Index < Layers->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Layers)[Index].IsValid() ? (*Layers)[Index]->AsObject() : nullptr;
        if (!Entry)
        {
            OutWhy = FString::Printf(TEXT("layers[%d] is not an object."), Index);
            return false;
        }
        FWearLayer& Layer = Out.Layers.AddDefaulted_GetRef();
        const FString Agent = GetJsonStringField(Entry, TEXT("agent"), TEXT("rain")).ToLower();
        Layer.Agent = Agent == TEXT("dust") ? EAgent::Dust : Agent == TEXT("splash") ? EAgent::Splash : EAgent::Rain;
        Layer.Name = GetJsonStringField(Entry, TEXT("name"), FString::Printf(TEXT("layer%d"), Index + 1));
        Layer.MinShare = FMath::Clamp(GetJsonNumberField(Entry, TEXT("minShare"), 0.3), 0.0, 1.0);
        Layer.RequireShare = FMath::Max(Layer.MinShare, GetJsonNumberField(Entry, TEXT("requireShare"), 2.0));
        if (McpZones::Find(Out.Zones, Layer.Name) != INDEX_NONE)
        {
            OutWhy = FString::Printf(TEXT("two layers are named '%s': give each layer a name of its own."), *Layer.Name);
            return false;
        }
        McpZones::FZone& Zone = Out.Zones.Zones.AddDefaulted_GetRef();
        Zone.Name = Layer.Name;
        Zone.Weight = FMath::Max(GetJsonNumberField(Entry, TEXT("weight"), 1.0), 1.0e-6);
    }
    McpZones::FZone& Clean = Out.Zones.Zones.AddDefaulted_GetRef();
    Clean.Name = TEXT("(clean)");
    Clean.Weight = FMath::Max(GetJsonNumberField(*Wear, TEXT("cleanWeight"), 1.0), 1.0e-6);
    const TArray<TSharedPtr<FJsonValue>>* Apart = nullptr;
    for (const TSharedPtr<FJsonValue>& Pair : (*Wear)->TryGetArrayField(TEXT("apart"), Apart) && Apart ? *Apart : TArray<TSharedPtr<FJsonValue>>())
    {
        const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
        const int32 A = Pair.IsValid() && Pair->TryGetArray(Names) && Names && Names->Num() == 2 ? McpZones::Find(Out.Zones, (*Names)[0]->AsString()) : INDEX_NONE;
        const int32 B = A != INDEX_NONE ? McpZones::Find(Out.Zones, (*Names)[1]->AsString()) : INDEX_NONE;
        if (A == INDEX_NONE || B == INDEX_NONE || A >= Out.Layers.Num() || B >= Out.Layers.Num())
        {
            OutWhy = TEXT("each wear.apart entry is a pair of layer names (a layer named twice never abuts itself).");
            return false;
        }
        Out.Zones.Apart.Emplace(A, B);
    }
    return true;
}

FWearPlan LayWear(const FWearSpec& Spec, const TMap<EAgent, FBins>& Traced, double Deadline)
{
    FWearPlan Plan;
    const int32 L = Spec.Layers.Num();
    TMap<EAgent, double> Most;
    // Every traced cell, grouped by its face plane: the face and the cell coordinate along the face's axis.
    TMap<FIntPoint, TArray<uint64>> Planes;
    for (const TPair<EAgent, FBins>& Agent : Traced)
    {
        Most.Add(Agent.Key, Agent.Value.MaxAmount());
        for (const TPair<uint64, FBin>& Cell : Agent.Value.Cells)
        {
            const FIntVector4 At = Decode(Cell.Key);
            TArray<uint64>& Keys = Planes.FindOrAdd(FIntPoint(At.W, At[At.W / 2]));
            if (!Keys.Contains(Cell.Key))
            {
                Keys.Add(Cell.Key);
            }
        }
    }
    const auto Share = [&](const FWearLayer& Layer, uint64 Key) {
        const FBins* Bins = Traced.Find(Layer.Agent);
        const FBin* Bin = Bins ? Bins->Cells.Find(Key) : nullptr;
        return Bin && Most.FindRef(Layer.Agent) > 0.0 ? Bin->Amount / Most.FindRef(Layer.Agent) : 0.0;
    };
    Plan.bSolved = true;
    Plan.Spots.SetNum(L);
    for (const TPair<FIntPoint, TArray<uint64>>& Plane : Planes)
    {
        int32 U = 0, V = 0;
        PlaneAxes(Plane.Key.X / 2, U, V);
        FIntPoint Min(TNumericLimits<int32>::Max()), Max(TNumericLimits<int32>::Lowest());
        for (const uint64 Key : Plane.Value)
        {
            const FIntVector4 At = Decode(Key);
            Min = FIntPoint(FMath::Min(Min.X, At[U]), FMath::Min(Min.Y, At[V]));
            Max = FIntPoint(FMath::Max(Max.X, At[U]), FMath::Max(Max.Y, At[V]));
        }
        const int32 Width = Max.X - Min.X + 1, Height = Max.Y - Min.Y + 1;
        if (int64(Width) * Height > MaxPlaneCells)
        {
            Plan.bSolved = false;
            Plan.Why = FString::Printf(TEXT("a face plane spans %d x %d cells: use a larger wear.cellCm"), Width, Height);
            return Plan;
        }
        // Cells with nothing traced are empty; a layer is allowed from its minShare, clean below every requireShare.
        TArray<uint64> Allowed, KeyAt;
        Allowed.Init(uint64(1) << 63, Width * Height);
        KeyAt.Init(0, Width * Height);
        for (const uint64 Key : Plane.Value)
        {
            const FIntVector4 At = Decode(Key);
            const int32 Cell = (At[V] - Min.Y) * Width + (At[U] - Min.X);
            uint64 Bits = uint64(1) << L;
            for (int32 Index = 0; Index < L; ++Index)
            {
                const double Gathered = Share(Spec.Layers[Index], Key);
                Bits |= Gathered >= Spec.Layers[Index].MinShare && Gathered > 0.0 ? uint64(1) << Index : 0;
                Bits &= Gathered >= Spec.Layers[Index].RequireShare ? ~(uint64(1) << L) : ~uint64(0);
            }
            Plan.Required += (Bits >> L) & 1 ? 0 : 1;
            Allowed[Cell] = Bits;
            KeyAt[Cell] = Key;
            ++Plan.Cells;
        }
        const McpZones::FZoneMap Map = McpZones::SolveAllowed(Spec.Zones, Allowed, Width, Height, Deadline);
        Plan.Backtracks += Map.Backtracks;
        ++Plan.Planes;
        if (!Map.bSolved)
        {
            Plan.bSolved = false;
            const FBin* Any = nullptr;
            for (const TPair<EAgent, FBins>& Agent : Traced) Any = Any ? Any : Agent.Value.Cells.Find(Plane.Value[0]);
            const FVector Near = Any ? Any->Position() : FVector::ZeroVector;
            Plan.Why = FString::Printf(TEXT("on the face plane of '%s' near (%.0f, %.0f, %.0f) the required wear cannot keep wear.apart: raise requireShare or drop a pair"),
                                       Any && Any->Actor ? *Any->Actor->GetActorLabel() : TEXT("?"), Near.X, Near.Y, Near.Z);
            return Plan;
        }
        for (int32 Cell = 0; Cell < Map.Zone.Num(); ++Cell)
        {
            const int32 Layer = Map.Zone[Cell];
            if (Layer == INDEX_NONE || Layer >= L)
            {
                continue;
            }
            const FBin& Bin = Traced[Spec.Layers[Layer].Agent].Cells[KeyAt[Cell]];
            Plan.Spots[Layer].Add({Bin.Position(), Bin.Normal(), Share(Spec.Layers[Layer], KeyAt[Cell]), Bin.Actor});
            ++Plan.Laid;
        }
        if (Plan.Laid > MaxLaid)
        {
            Plan.bSolved = false;
            Plan.Why = FString::Printf(TEXT("more than %d decals would be laid: use a larger wear.cellCm or higher minShare"), MaxLaid);
            return Plan;
        }
    }
    return Plan;
}

int32 JudgeWear(const TArray<const ADecalActor*>& Decals, const TArray<const AActor*>& Surfaces, const TSharedPtr<FJsonObject>& Payload, int32& OutChecked,
                TArray<FString>& OutViolations)
{
    FWearSpec Spec;
    bool bAsked = false;
    FString Why;
    OutChecked = 0;
    if (!ReadWear(Payload, Spec, bAsked, Why))
    {
        return 0;   // no wear asked (the handlers refuse a wear that does not read)
    }
    // Each decal's layer by its material, and its cell from where it stands and the way it projects (into the surface).
    TArray<UMaterialInterface*> Materials;
    const TArray<TSharedPtr<FJsonValue>>& Layers = Payload->GetArrayField(TEXT("layers"));
    for (const TSharedPtr<FJsonValue>& Entry : Layers)
    {
        const FString Path = SanitizeProjectRelativePath(GetJsonStringField(Entry->AsObject(), TEXT("materialPath")));
        Materials.Add(Path.IsEmpty() ? nullptr : Cast<UMaterialInterface>(McpLoadAsset(Path)));
    }
    struct FPlaced
    {
        int32 Layer;
        FIntVector4 Cell;
        const AActor* Surface;
        const ADecalActor* Decal;
    };
    TArray<FPlaced> Placed;
    for (int32 Index = 0; Index < Decals.Num(); ++Index)
    {
        const UDecalComponent* Component = Decals[Index]->GetDecal();
        const int32 Layer = Component ? Materials.IndexOfByKey(Component->GetDecalMaterial()) : INDEX_NONE;
        if (Layer != INDEX_NONE && Surfaces.IsValidIndex(Index) && Surfaces[Index])
        {
            const FTransform Transform = Component->GetComponentTransform();
            Placed.Add({Layer, CellOf(Transform.GetLocation(), -Transform.GetUnitAxis(EAxis::X), Spec.CellCm), Surfaces[Index], Decals[Index]});
        }
    }
    OutChecked = Placed.Num();
    int32 Failed = 0;
    for (int32 A = 0; A < Placed.Num(); ++A)
    {
        for (int32 B = A + 1; B < Placed.Num(); ++B)
        {
            const FIntVector4 &CA = Placed[A].Cell, &CB = Placed[B].Cell;
            const int32 Axis = CA.W / 2;
            int32 U = 0, V = 0;
            PlaneAxes(Axis, U, V);
            const bool bBeside = CA.W == CB.W && CA[Axis] == CB[Axis] && FMath::Abs(CA[U] - CB[U]) + FMath::Abs(CA[V] - CB[V]) == 1;
            const FIntPoint Pair(Placed[A].Layer, Placed[B].Layer);
            if (bBeside && Placed[A].Surface == Placed[B].Surface && (Spec.Zones.Apart.Contains(Pair) || Spec.Zones.Apart.Contains(FIntPoint(Pair.Y, Pair.X))))
            {
                ++Failed;
                OutViolations.Add(FString::Printf(TEXT("'%s' (%s) beside '%s' (%s), which wear keeps apart"), *Placed[A].Decal->GetActorLabel(), *Spec.Layers[Pair.X].Name,
                                                  *Placed[B].Decal->GetActorLabel(), *Spec.Layers[Pair.Y].Name));
            }
        }
    }
    return Failed;
}
} // namespace McpWeathering
