// Copyright (c) 2025 EngineWire Contributors
//
// Zones laid by the collapse (McpZones.h): one variant per zone and one empty variant for cells off the ground, rules
// for which may stand side by side, each cell's variants narrowed to the zones its ground suits.

#include "Domains/Environment/Zones/McpZones.h"

#include "Domains/Environment/Modules/McpModuleKit.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"

namespace McpZones
{
namespace
{
constexpr int32 MaxZones = 62;  // a cell's allowed pieces are 63 bits and the empty cell's own

bool KeptApart(const FZoneSpec& Spec, int32 A, int32 B)
{
    return Spec.Apart.Contains(FIntPoint(A, B)) || Spec.Apart.Contains(FIntPoint(B, A));
}

void ReadRange(const TSharedPtr<FJsonObject>& Entry, const TCHAR* Field, double& Min, double& Max)
{
    const TSharedPtr<FJsonObject>* Range = nullptr;
    if (Entry->TryGetObjectField(Field, Range) && Range)
    {
        Min = GetJsonNumberField(*Range, TEXT("min"), Min);
        Max = GetJsonNumberField(*Range, TEXT("max"), Max);
    }
}
} // namespace

int32 FZoneMap::At(const FVector2D& Point) const
{
    const int32 X = FMath::RoundToInt((Point.X - Origin.X) / Cell), Y = FMath::RoundToInt((Point.Y - Origin.Y) / Cell);
    return X < 0 || Y < 0 || X >= Width || Y >= Height ? INDEX_NONE : Zone[Y * Width + X];
}

bool Suits(const FZone& Zone, const FZoneCell& Cell)
{
    return Cell.bGround && Cell.SlopeDeg >= Zone.MinSlopeDeg && Cell.SlopeDeg <= Zone.MaxSlopeDeg && Cell.HeightCm >= Zone.MinHeightCm &&
           Cell.HeightCm <= Zone.MaxHeightCm && Cell.ClearanceCm >= Zone.MinClearanceCm;
}

FZoneMap SolveAllowed(const FZoneSpec& Spec, const TArray<uint64>& Allowed, int32 Width, int32 Height, double Deadline)
{
    FZoneMap Map;
    Map.Cell = Spec.CellCm;
    Map.Width = Width;
    Map.Height = Height;
    Map.Zone.Init(INDEX_NONE, Width * Height);
    const int32 Z = Spec.Zones.Num();
    if (Z == 0 || Z > MaxZones || Allowed.Num() != Width * Height)
    {
        Map.Why = Z == 0 ? TEXT("no zones were asked") : Z > MaxZones ? FString::Printf(TEXT("more than %d zones"), MaxZones) : TEXT("the cells do not fill the grid");
        return Map;
    }
    McpModuleKit::FModuleProblem In;
    In.Size = FIntVector(Width, Height, 1);
    In.Seed = Spec.Seed;
    In.MaxBacktracks = Spec.MaxBacktracks;
    In.Attempts = Spec.Attempts;
    In.Deadline = Deadline;
    for (bool& bOpen : In.OpenSide)
    {
        bOpen = true;
    }
    for (int32 Index = 0; Index <= Z; ++Index)
    {
        McpModuleKit::FModuleVariant& Variant = In.Variants.AddDefaulted_GetRef();
        Variant.Module = Index < Z ? Index : INDEX_NONE;
        Variant.Weight = Index < Z ? FMath::Max(Spec.Zones[Index].Weight, 1.0e-6) : 1.0;
    }
    const int32 V = Z + 1;
    In.Adjacency.Init(1, 6 * V * V);
    for (int32 Side = 0; Side < 4; ++Side)
    {
        for (int32 A = 0; A < Z; ++A)
        {
            for (int32 B = 0; B < Z; ++B)
            {
                In.Adjacency[(Side * V + A) * V + B] = KeptApart(Spec, A, B) ? 0 : 1;
            }
        }
    }
    // A cell's pieces are module bits, bit 63 the empty module: the allowed zones as they are.
    In.CellPieces = Allowed;
    const McpModuleKit::FModuleLayout Layout = McpModuleKit::Solve(In);
    Map.Backtracks = Layout.Backtracks;
    Map.bSolved = Layout.bSolved;
    Map.Why = Layout.Why;
    for (int32 Cell = 0; Cell < Layout.Placed.Num() && Layout.bSolved; ++Cell)
    {
        Map.Zone[Cell] = In.Variants[Layout.Placed[Cell]].Module;
    }
    return Map;
}

FZoneMap Solve(const FZoneSpec& Spec, const TArray<FZoneCell>& Cells, int32 Width, int32 Height, double Deadline)
{
    TArray<uint64> Allowed;
    int32 Unsuited = 0;
    for (const FZoneCell& Cell : Cells)
    {
        uint64 Bits = Cell.bGround ? 0 : uint64(1) << 63;
        for (int32 Index = 0; Index < Spec.Zones.Num() && Index < MaxZones && Cell.bGround; ++Index)
        {
            Bits |= Suits(Spec.Zones[Index], Cell) ? uint64(1) << Index : 0;
        }
        Unsuited += Bits == 0 ? 1 : 0;
        Allowed.Add(Bits);
    }
    if (Unsuited > 0)
    {
        FZoneMap Map;
        Map.Cell = Spec.CellCm;
        Map.Width = Width;
        Map.Height = Height;
        Map.Zone.Init(INDEX_NONE, Width * Height);
        Map.Why = FString::Printf(TEXT("%d ground cell(s) suit no zone (their slope, height or clearance is outside every zone's)"), Unsuited);
        return Map;
    }
    return SolveAllowed(Spec, Allowed, Width, Height, Deadline);
}

FZoneIssues Check(const FZoneSpec& Spec, const FZoneMap& Map, const TArray<FZoneCell>& Cells)
{
    FZoneIssues Out;
    for (int32 Y = 0; Y < Map.Height; ++Y)
    {
        for (int32 X = 0; X < Map.Width; ++X)
        {
            const int32 Cell = Y * Map.Width + X, Zone = Map.Zone[Cell];
            const bool bValid = Spec.Zones.IsValidIndex(Zone);
            if (bValid ? !Suits(Spec.Zones[Zone], Cells[Cell]) : Cells[Cell].bGround)
            {
                Out.Unsuited.Add(Cell);
            }
            const int32 Right = X + 1 < Map.Width ? Map.Zone[Cell + 1] : INDEX_NONE;
            const int32 Up = Y + 1 < Map.Height ? Map.Zone[Cell + Map.Width] : INDEX_NONE;
            if (bValid && Spec.Zones.IsValidIndex(Right) && KeptApart(Spec, Zone, Right))
            {
                Out.Touching.Emplace(Cell, Cell + 1);
            }
            if (bValid && Spec.Zones.IsValidIndex(Up) && KeptApart(Spec, Zone, Up))
            {
                Out.Touching.Emplace(Cell, Cell + Map.Width);
            }
        }
    }
    return Out;
}

int32 Find(const FZoneSpec& Spec, const FString& Name)
{
    return Spec.Zones.IndexOfByPredicate([&Name](const FZone& Zone) { return Zone.Name.Equals(Name, ESearchCase::IgnoreCase); });
}

bool ReadSpec(const TSharedPtr<FJsonObject>& Json, FZoneSpec& Out, FString& OutWhy)
{
    const TArray<TSharedPtr<FJsonValue>>* Zones = nullptr;
    if (!Json || !Json->TryGetArrayField(TEXT("zones"), Zones) || !Zones || Zones->Num() == 0 || Zones->Num() > MaxZones)
    {
        OutWhy = FString::Printf(TEXT("zones.zones needs 1 to %d entries"), MaxZones);
        return false;
    }
    Out.CellCm = FMath::Clamp(GetJsonNumberField(Json, TEXT("cellCm"), 400.0), 25.0, 10000.0);
    Out.Seed = GetJsonIntField(Json, TEXT("seed"), 1);
    Out.MaxBacktracks = FMath::Clamp(GetJsonIntField(Json, TEXT("maxBacktracks"), 2000), 0, 100000);
    for (const TSharedPtr<FJsonValue>& Value : *Zones)
    {
        const TSharedPtr<FJsonObject> Entry = Value.IsValid() ? Value->AsObject() : nullptr;
        FZone Zone;
        Zone.Name = Entry ? GetJsonStringField(Entry, TEXT("name"), FString()) : FString();
        if (Zone.Name.IsEmpty() || Find(Out, Zone.Name) != INDEX_NONE)
        {
            OutWhy = TEXT("each zone needs a name of its own");
            return false;
        }
        Zone.Weight = FMath::Max(GetJsonNumberField(Entry, TEXT("weight"), 1.0), 1.0e-6);
        ReadRange(Entry, TEXT("slopeDeg"), Zone.MinSlopeDeg, Zone.MaxSlopeDeg);
        ReadRange(Entry, TEXT("heightCm"), Zone.MinHeightCm, Zone.MaxHeightCm);
        Zone.MinClearanceCm = GetJsonNumberField(Entry, TEXT("minClearanceCm"), 0.0);
        Out.Zones.Add(Zone);
    }
    const TArray<TSharedPtr<FJsonValue>>* Apart = nullptr;
    for (const TSharedPtr<FJsonValue>& Pair : Json->TryGetArrayField(TEXT("apart"), Apart) && Apart ? *Apart : TArray<TSharedPtr<FJsonValue>>())
    {
        const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
        const int32 A = Pair.IsValid() && Pair->TryGetArray(Names) && Names && Names->Num() == 2 ? Find(Out, (*Names)[0]->AsString()) : INDEX_NONE;
        const int32 B = A != INDEX_NONE ? Find(Out, (*Names)[1]->AsString()) : INDEX_NONE;
        if (B == INDEX_NONE)
        {
            OutWhy = TEXT("each zones.apart entry is a pair of zone names asked in zones");
            return false;
        }
        Out.Apart.Emplace(A, B);
    }
    return true;
}

TSharedPtr<FJsonObject> MapToJson(const FZoneSpec& Spec, const FZoneMap& Map)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Origin{MakeShared<FJsonValueNumber>(Map.Origin.X), MakeShared<FJsonValueNumber>(Map.Origin.Y)};
    Out->SetArrayField(TEXT("originCm"), Origin);
    Out->SetNumberField(TEXT("cellCm"), Map.Cell);
    Out->SetNumberField(TEXT("width"), Map.Width);
    Out->SetNumberField(TEXT("height"), Map.Height);
    TArray<TSharedPtr<FJsonValue>> Names, Cells, Counts;
    TArray<int32> Count;
    Count.Init(0, Spec.Zones.Num());
    for (const int32 Zone : Map.Zone)
    {
        Cells.Add(MakeShared<FJsonValueNumber>(Zone));
        Count[Spec.Zones.IsValidIndex(Zone) ? Zone : 0] += Spec.Zones.IsValidIndex(Zone) ? 1 : 0;
    }
    for (int32 Index = 0; Index < Spec.Zones.Num(); ++Index)
    {
        Names.Add(MakeShared<FJsonValueString>(Spec.Zones[Index].Name));
        Counts.Add(MakeShared<FJsonValueNumber>(Count[Index]));
    }
    Out->SetArrayField(TEXT("zones"), Names);
    Out->SetArrayField(TEXT("cells"), Cells);
    Out->SetArrayField(TEXT("cellsPerZone"), Counts);
    Out->SetNumberField(TEXT("backtracks"), Map.Backtracks);
    return Out;
}

bool ReadMap(const TSharedPtr<FJsonObject>& Json, const FZoneSpec& Spec, FZoneMap& Out, FString& OutWhy)
{
    const TArray<TSharedPtr<FJsonValue>>* Origin = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Names = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
    OutWhy = TEXT("zoneMap needs originCm [x, y], cellCm, width, height, zones and cells, as compile_vegetation returned it");
    if (!Json || !Json->TryGetArrayField(TEXT("originCm"), Origin) || !Origin || Origin->Num() != 2 || !Json->TryGetArrayField(TEXT("zones"), Names) || !Names ||
        !Json->TryGetArrayField(TEXT("cells"), Cells) || !Cells)
    {
        return false;
    }
    Out.Origin = FVector2D((*Origin)[0]->AsNumber(), (*Origin)[1]->AsNumber());
    Out.Cell = GetJsonNumberField(Json, TEXT("cellCm"), 0.0);
    Out.Width = GetJsonIntField(Json, TEXT("width"), 0);
    Out.Height = GetJsonIntField(Json, TEXT("height"), 0);
    if (Out.Cell <= 0.0 || Out.Width <= 0 || Out.Height <= 0 || Cells->Num() != Out.Width * Out.Height)
    {
        return false;
    }
    // The map's own zone order mapped onto the zones asked, by name.
    TArray<int32> Remap;
    for (const TSharedPtr<FJsonValue>& Name : *Names)
    {
        Remap.Add(Find(Spec, Name->AsString()));
    }
    for (const TSharedPtr<FJsonValue>& Cell : *Cells)
    {
        const int32 Index = FMath::RoundToInt(Cell->AsNumber());
        Out.Zone.Add(Remap.IsValidIndex(Index) ? Remap[Index] : INDEX_NONE);
    }
    Out.bSolved = true;
    OutWhy.Reset();
    return true;
}
} // namespace McpZones
