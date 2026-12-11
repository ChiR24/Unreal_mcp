// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpAcousticAnalysis
{
namespace
{
TArray<TSharedPtr<FJsonValue>> BandArray(const McpAcoustic::FBands& Values, double Scale)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Out.Add(MakeShared<FJsonValueNumber>(McpRoundTo(Values[Band], Scale)));
    }
    return Out;
}

TSharedPtr<FJsonObject> Point(const FVector& At)
{
    return McpHandlerUtils::VectorToJson(FVector(FMath::RoundToDouble(At.X), FMath::RoundToDouble(At.Y), FMath::RoundToDouble(At.Z)));
}

bool ReadVector(const TSharedPtr<FJsonObject>& Payload, const TCHAR* Field, FVector& Out)
{
    const TSharedPtr<FJsonObject>* Object = nullptr;
    if (!Payload->TryGetObjectField(Field, Object))
    {
        return false;
    }
    Out = ReadJsonVector(Payload->TryGetField(Field), FVector::ZeroVector);
    return true;
}

// A surface override: a built-in name, or absorption per band (6 values, 125 Hz-4 kHz) with scattering and density.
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
        Out.Absorption[Band] = FMath::Clamp((*Absorption)[Band]->AsNumber(), 0.0, 0.99);
    }
    Out.Scattering = FMath::Clamp((*Object)->HasField(TEXT("scattering")) ? (*Object)->GetNumberField(TEXT("scattering")) : 0.1, 0.0, 1.0);
    Out.DensityKgM3 = (*Object)->HasField(TEXT("density")) ? (*Object)->GetNumberField(TEXT("density")) : 1200.0;
    return true;
}
} // namespace

bool ReadOptions(const TSharedPtr<FJsonObject>& Payload, FOptions& Out, FString& OutError)
{
    if (!ReadVector(Payload, TEXT("center"), Out.Centre) || !ReadVector(Payload, TEXT("size"), Out.Size))
    {
        OutError = TEXT("Give center and size: the region (cm) to read as rooms, enclosing the building or space with some air around it.");
        return false;
    }
    if (Out.Size.GetMin() < 100.0)
    {
        OutError = TEXT("size must be at least 100 cm on every axis.");
        return false;
    }
    double Number = 0.0;
    if (Payload->TryGetNumberField(TEXT("yaw"), Number))
    {
        Out.YawDeg = Number;
    }
    Payload->TryGetNumberField(TEXT("cellSize"), Out.CellCm);
    Payload->TryGetNumberField(TEXT("mergeRatio"), Out.MergeRatio);
    Payload->TryGetNumberField(TEXT("minRoomVolume"), Out.MinRoomM3);
    Payload->TryGetNumberField(TEXT("temperature"), Out.Trace.TemperatureC);
    Payload->TryGetNumberField(TEXT("humidity"), Out.Trace.HumidityPct);
    int32 Whole = 0;
    if (Payload->TryGetNumberField(TEXT("rays"), Whole))
    {
        Out.Trace.Rays = FMath::Clamp(Whole, 500, 50000);
    }
    if (Payload->TryGetNumberField(TEXT("imageOrder"), Whole))
    {
        Out.Trace.ImageOrder = FMath::Clamp(Whole, 0, 3);
    }
    Out.Trace.MaxSeconds = 8.0;
    Out.Trace.Reach = Out.Size.Size() + 2000.0;
    Out.MergeRatio = FMath::Clamp(Out.MergeRatio, 0.1, 1.0);
    Out.CellCm = Out.CellCm > 0.0 ? FMath::Clamp(Out.CellCm, 10.0, 200.0) : 0.0;
    Payload->TryGetStringField(TEXT("prefix"), Out.Prefix);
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

void BoxInWorld(const FResult& Result, const FBox& Box, FVector& OutCentre, FVector& OutSize, double& OutYaw)
{
    OutCentre = Result.Grid.Frame.TransformPosition(Box.GetCenter());
    OutSize = Box.GetSize();
    OutYaw = Result.Grid.Frame.Rotator().Yaw;
}

TSharedPtr<FJsonObject> RoomJson(const FRoomResult& Room, const FResult& Result)
{
    (void)Result;
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("room"), Room.Index);
    Out->SetNumberField(TEXT("volumeM3"), McpRoundTo(Room.VolumeM3, 10.0));
    Out->SetNumberField(TEXT("surfaceM2"), McpRoundTo(Room.SurfaceM2, 10.0));
    Out->SetNumberField(TEXT("meanFreePathM"), McpRoundTo(Room.MeanFreePathM, 100.0));
    Out->SetNumberField(TEXT("openShare"), McpRoundTo(Room.OpenShare, 1000.0));
    Out->SetBoolField(TEXT("outdoors"), Room.bOutdoors);
    Out->SetObjectField(TEXT("source"), Point(Room.Source));
    Out->SetNumberField(TEXT("receivers"), Room.Receivers.Num());
    Out->SetNumberField(TEXT("imageSources"), Room.Images);
    Out->SetArrayField(TEXT("t30"), BandArray(Room.Iso.T30, 100.0));
    Out->SetArrayField(TEXT("edt"), BandArray(Room.Iso.Edt, 100.0));
    Out->SetArrayField(TEXT("c50"), BandArray(Room.Iso.C50, 10.0));
    Out->SetArrayField(TEXT("c80"), BandArray(Room.Iso.C80, 10.0));
    Out->SetArrayField(TEXT("d50"), BandArray(Room.Iso.D50, 100.0));
    // An outdoors room has no reverb: its mixing time and reflections are not read, and only a fitted room has a reverb.
    if (!Room.bOutdoors)
    {
        Out->SetNumberField(TEXT("mixingTimeMs"), McpRoundTo(1000.0 * Room.Target.MixingTime, 10.0));
        Out->SetNumberField(TEXT("reflectionsDelayMs"), McpRoundTo(1000.0 * Room.Target.ReflectionsDelay, 10.0));
    }
    if (!Room.bOutdoors && Room.Heard.bDecayRead)
    {
        TSharedPtr<FJsonObject> Reverb = MakeShared<FJsonObject>();
        const McpAcousticReverb::FParams& P = Room.Reverb;
        Reverb->SetNumberField(TEXT("decayTime"), McpRoundTo(P.DecayTime, 1000.0));
        Reverb->SetNumberField(TEXT("decayHFRatio"), McpRoundTo(P.DecayHFRatio, 1000.0));
        Reverb->SetNumberField(TEXT("airAbsorptionGainHF"), McpRoundTo(P.AirAbsorptionGainHF, 1000.0));
        Reverb->SetNumberField(TEXT("reflectionsGain"), McpRoundTo(P.ReflectionsGain, 1000.0));
        Reverb->SetNumberField(TEXT("gainHF"), McpRoundTo(P.GainHF, 1000.0));
        Reverb->SetNumberField(TEXT("reflectionsDelay"), McpRoundTo(P.ReflectionsDelay, 10000.0));
        Reverb->SetNumberField(TEXT("lateDelay"), McpRoundTo(P.LateDelay, 10000.0));
        Reverb->SetNumberField(TEXT("volume"), McpRoundTo(P.Volume, 1000.0));
        Out->SetObjectField(TEXT("reverb"), Reverb);
        TSharedPtr<FJsonObject> Heard = MakeShared<FJsonObject>();
        Heard->SetNumberField(TEXT("t30Mid"), McpRoundTo(Room.Heard.T30Mid, 1000.0));
        Heard->SetNumberField(TEXT("targetT30Mid"), McpRoundTo(Room.Target.T30Mid, 1000.0));
        Heard->SetNumberField(TEXT("t30HighRatio"), McpRoundTo(Room.Heard.T30HighRatio, 1000.0));
        Heard->SetNumberField(TEXT("targetT30HighRatio"), McpRoundTo(Room.Target.T30HighRatio, 1000.0));
        Heard->SetNumberField(TEXT("earlyLateDb"), McpRoundTo(Room.Heard.EarlyLateDb, 10.0));
        Heard->SetNumberField(TEXT("targetEarlyLateDb"), McpRoundTo(Room.Target.EarlyLateDb, 10.0));
        Out->SetObjectField(TEXT("engineReverb"), Heard);
    }
    TSharedPtr<FJsonObject> Insulation = MakeShared<FJsonObject>();
    Insulation->SetNumberField(TEXT("openAreaM2"), McpRoundTo(Room.OpenAreaM2, 100.0));
    Insulation->SetNumberField(TEXT("wallAreaM2"), McpRoundTo(Room.WallAreaM2, 10.0));
    Insulation->SetArrayField(TEXT("levelDifferenceDb"), BandArray(Room.LevelDifferenceDb, 10.0));
    Insulation->SetNumberField(TEXT("exteriorVolume"), McpRoundTo(Room.ExteriorVolume, 1000.0));
    Insulation->SetNumberField(TEXT("exteriorLpfHz"), FMath::RoundToDouble(Room.ExteriorLpfHz));
    Out->SetObjectField(TEXT("insulation"), Insulation);
    Out->SetNumberField(TEXT("boxes"), Room.Boxes.Num());
    Out->SetNumberField(TEXT("covered"), McpRoundTo(Room.Covered, 1000.0));
    TArray<TSharedPtr<FJsonValue>> Notes;
    for (const FString& Note : Room.Notes)
    {
        Notes.Add(MakeShared<FJsonValueString>(Note));
    }
    Out->SetArrayField(TEXT("notes"), Notes);
    return Out;
}
} // namespace McpAcousticAnalysis
