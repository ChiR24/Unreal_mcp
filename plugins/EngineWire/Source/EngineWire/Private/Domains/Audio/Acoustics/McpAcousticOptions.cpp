// Copyright (c) 2025 EngineWire Contributors

// McpAcousticAnalysis::ReadOptions: the region and its tracing as the caller gives them. Every number is refused, never
// clamped, when it is not finite or lies outside the range the capability record declares for it.

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Dom/JsonValue.h"

namespace McpAcousticAnalysis
{
namespace
{
// The value at Field when it is a finite number in [Min, Max]: absent leaves Out as it is; anything else is refused.
bool ReadNumber(const TSharedPtr<FJsonObject>& Object, const FString& Name, const TCHAR* Field, double Min, double Max, double& Out, FString& OutError)
{
    const TSharedPtr<FJsonValue> Value = Object->TryGetField(Field);
    if (!Value.IsValid())
    {
        return true;
    }
    const double Number = Value->Type == EJson::Number ? Value->AsNumber() : 0.0;
    if (Value->Type != EJson::Number || !FMath::IsFinite(Number) || Number < Min || Number > Max)
    {
        const bool bLow = Min > -TNumericLimits<double>::Max(), bHigh = Max < TNumericLimits<double>::Max();
        const FString Range = bLow && bHigh ? FString::Printf(TEXT(" from %g to %g"), Min, Max)
                              : bLow        ? FString::Printf(TEXT(" of at least %g"), Min)
                                            : FString();
        OutError = FString::Printf(TEXT("%s must be a number%s."), *Name, *Range);
        return false;
    }
    Out = Number;
    return true;
}

// The same for a whole number.
bool ReadWhole(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, int32 Min, int32 Max, int32& Out, FString& OutError)
{
    double Number = Out;
    if (!ReadNumber(Object, Field, Field, Min, Max, Number, OutError))
    {
        return false;
    }
    if (Number != FMath::FloorToDouble(Number))
    {
        OutError = FString::Printf(TEXT("%s must be a whole number from %d to %d."), Field, Min, Max);
        return false;
    }
    Out = int32(Number);
    return true;
}

// {x, y, z} of finite numbers, each in [Min, Max]; false with OutError when absent or malformed.
bool ReadPoint(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, double Min, double Max, FVector& Out, FString& OutError)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (!Payload->TryGetObjectField(Field, Object))
    {
        OutError = TEXT("Give center and size: the region (cm) to read as rooms, enclosing the building or space with some air around it.");
        return false;
    }
    const TCHAR* Axes[3] = {TEXT("x"), TEXT("y"), TEXT("z")};
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (!(*Object)->HasField(Axes[Axis]))
        {
            OutError = FString::Printf(TEXT("%s needs x, y and z."), Field);
            return false;
        }
        if (!ReadNumber(*Object, FString::Printf(TEXT("%s.%s"), Field, Axes[Axis]), Axes[Axis], Min, Max, Out[Axis], OutError))
        {
            return false;
        }
    }
    return true;
}

// A surface override: a built-in name, or absorption per band (6 values from 0 to 0.99, 125 Hz-4 kHz) with scattering
// (0 to 1, default 0.1) and density (kg/m3 over 0, default 1200).
bool ReadSurface(const FString& Word, const TSharedPtr<FJsonValue>& Value, McpAcoustic::FSurface& Out, FString& OutError)
{
    FString Name;
    if (Value->TryGetString(Name))
    {
        const McpAcoustic::FSurface* Known = McpAcoustic::FindSurface(Name);
        if (!Known)
        {
            OutError = FString::Printf(TEXT("surfaces.%s: no built-in surface '%s'."), *Word, *Name);
            return false;
        }
        Out = *Known;
        return true;
    }
    const TSharedPtr<FJsonObject>* Object = nullptr;
    const TArray<TSharedPtr<FJsonValue>>* Absorption = nullptr;
    if (!Value->TryGetObject(Object) || !(*Object)->TryGetArrayField(TEXT("absorption"), Absorption) || Absorption->Num() != McpAcoustic::Bands)
    {
        OutError = FString::Printf(TEXT("surfaces.%s: give a built-in surface name or {absorption: [6 values, 125 Hz to 4 kHz]}."), *Word);
        return false;
    }
    Out.Name = Word.ToLower();
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        const TSharedPtr<FJsonValue>& Each = (*Absorption)[Band];
        const double Number = Each.IsValid() && Each->Type == EJson::Number ? Each->AsNumber() : -1.0;
        if (!FMath::IsFinite(Number) || Number < 0.0 || Number > 0.99)
        {
            OutError = FString::Printf(TEXT("surfaces.%s.absorption: each of the 6 values must be a number from 0 to 0.99."), *Word);
            return false;
        }
        Out.Absorption[Band] = Number;
    }
    Out.Scattering = 0.1;
    Out.DensityKgM3 = 1200.0;
    if (!ReadNumber(*Object, FString::Printf(TEXT("surfaces.%s.scattering"), *Word), TEXT("scattering"), 0.0, 1.0, Out.Scattering, OutError))
    {
        return false;
    }
    // mcp-cap: input density (the mass law needs a mass: 0.001 kg/m3 up to 100000, past any building material)
    return ReadNumber(*Object, FString::Printf(TEXT("surfaces.%s.density"), *Word), TEXT("density"), 0.001, 100000.0, Out.DensityKgM3, OutError);
}
} // namespace

bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError)
{
    // mcp-cap: input size (at least 100 cm a side: a region thinner than that holds no room)
    if (!ReadPoint(Payload, TEXT("center"), -TNumericLimits<double>::Max(), TNumericLimits<double>::Max(), Out.Centre, OutError) ||
        !ReadPoint(Payload, TEXT("size"), 100.0, TNumericLimits<double>::Max(), Out.Size, OutError))
    {
        return false;
    }
    double Yaw = 0.0;
    if (Payload->HasField(TEXT("yaw")))
    {
        if (!ReadNumber(Payload, TEXT("yaw"), TEXT("yaw"), -TNumericLimits<double>::Max(), TNumericLimits<double>::Max(), Yaw, OutError))
        {
            return false;
        }
        Out.YawDeg = Yaw;
    }
    // mcp-cap: input cellSize (10 to 200 cm: finer grids outgrow memory, coarser ones close every doorway)
    // mcp-cap: input rays (500 to 50000 per room: fewer cannot read a decay, more only add time)
    // mcp-cap: input imageOrder (0 to 3: image sources grow with the power of the order)
    if (!ReadNumber(Payload, TEXT("cellSize"), TEXT("cellSize"), 10.0, 200.0, Out.CellCm, OutError) ||
        !ReadNumber(Payload, TEXT("mergeRatio"), TEXT("mergeRatio"), 0.1, 1.0, Out.MergeRatio, OutError) ||
        !ReadNumber(Payload, TEXT("minRoomVolume"), TEXT("minRoomVolume"), 0.5, 10000.0, Out.MinRoomM3, OutError) ||
        !ReadNumber(Payload, TEXT("temperature"), TEXT("temperature"), -20.0, 50.0, Out.Trace.TemperatureC, OutError) ||
        !ReadNumber(Payload, TEXT("humidity"), TEXT("humidity"), 1.0, 100.0, Out.Trace.HumidityPct, OutError) ||
        !ReadWhole(Payload, TEXT("rays"), 500, 50000, Out.Trace.Rays, OutError) || !ReadWhole(Payload, TEXT("imageOrder"), 0, 3, Out.Trace.ImageOrder, OutError))
    {
        return false;
    }
    Out.Trace.MaxSeconds = 8.0;
    Out.Trace.Reach = Out.Size.Size() + 2000.0;
    if (Payload->HasField(TEXT("prefix")))
    {
        if (!Payload->TryGetStringField(TEXT("prefix"), Out.Prefix) || Out.Prefix.IsEmpty() ||
            !FName::IsValidXName(Out.Prefix, INVALID_OBJECTNAME_CHARACTERS INVALID_LONGPACKAGE_CHARACTERS))
        {
            OutError = TEXT("prefix must be a name usable in an asset name (letters, digits, underscores).");
            return false;
        }
    }
    const TSharedPtr<FJsonObject>* Surfaces = nullptr;
    if (Payload->TryGetObjectField(TEXT("surfaces"), Surfaces))
    {
        for (const auto& Pair : (*Surfaces)->Values)
        {
            const FString Word(*Pair.Key);
            McpAcoustic::FSurface Surface;
            if (!ReadSurface(Word, Pair.Value, Surface, OutError))
            {
                return false;
            }
            Out.Overrides.Add(TPair<FString, McpAcoustic::FSurface>(Word, Surface));
        }
    }
    return true;
}
} // namespace McpAcousticAnalysis
