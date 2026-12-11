// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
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
} // namespace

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
    // Per band, whether t30 is a measured T30 (-5 to -35 dB) or, false, the T20 estimate of a decay that fell less.
    TArray<TSharedPtr<FJsonValue>> Measured;
    for (int32 Band = 0; Band < McpAcoustic::Bands; ++Band)
    {
        Measured.Add(MakeShared<FJsonValueBoolean>(Room.Iso.bT30[Band]));
    }
    Out->SetArrayField(TEXT("t30Measured"), Measured);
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
    if (Room.bFitted)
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
