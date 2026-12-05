// Copyright (c) 2025 EngineWire Contributors
//
// manage_audio measure_loudness: each Sound Wave's programme loudness (EBU R128, McpLoudness), loudness range, true peak
// and clipped runs from its own samples, the loudness it plays at through its Volume, and what fails the -1 dBTP ceiling
// (maxTruePeakDb), clipping and, when targetLufs is given, the loudness target; normalize_loudness sets the Volume that brings each to targetLufs, in one
// undo step.

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Safety/McpSafeOperationsAssetClassification.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
#include "Domains/AudioAuthoring/McpLoudness.h"
#include "Domains/AudioAuthoring/McpLoudnessReport.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Foundation/McpCapabilityPrincipal.h"

namespace McpAudioAuthoring
{
double LoudnessDb(double Linear)
{
    return Linear > 1e-6 ? 20.0 * FMath::LogX(10.0, Linear) : -120.0;
}

namespace
{
// The wave's samples (16-bit PCM as imported) to programme loudness and sample peak.
FLoudnessRow LoudnessOfWave(USoundWave* Wave)
{
    FLoudnessRow Row;
    Row.Wave = Wave;
    TArray<uint8> Pcm;
    uint32 SampleRate = 0;
    uint16 Channels = 0;
    if (!Wave->GetImportedSoundWaveData(Pcm, SampleRate, Channels) || SampleRate == 0 || Channels == 0)
    {
        return Row;
    }
    const int16* Samples = reinterpret_cast<const int16*>(Pcm.GetData());
    TArray<float> Interleaved;
    Interleaved.SetNumUninitialized(Pcm.Num() / int32(sizeof(int16)));
    double Peak = 0.0;
    for (int32 Index = 0; Index < Interleaved.Num(); ++Index)
    {
        Interleaved[Index] = Samples[Index] / 32768.f;
        Peak = FMath::Max(Peak, double(FMath::Abs(Interleaved[Index])));
    }
    Row.Lufs = McpLoudness::Integrated(Interleaved, Channels, int32(SampleRate));
    Row.PeakDb = LoudnessDb(Peak);
    Row.TruePeakDb = LoudnessDb(McpLoudness::TruePeak(Interleaved, Channels, int32(SampleRate)));
    Row.RangeLu = McpLoudness::Range(Interleaved, Channels, int32(SampleRate));
    Row.ClippedRuns = McpLoudness::ClippedRuns(Interleaved, Channels);
    return Row;
}

// soundPaths, else every Sound Wave under path (at most 500; OutFound says how many there were).
TArray<FString> WavesToMeasure(const TSharedPtr<FJsonObject>& Params, int32& OutFound)
{
    TArray<FString> Paths = McpHandlerUtils::GetStringArrayField(Params, TEXT("soundPaths"));
    OutFound = Paths.Num();
    // The registry names folders with no trailing slash: /Game/Audio/ matched nothing.
    FString Folder = GetJsonStringField(Params, TEXT("path"));
    while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
    {
        Folder.LeftChopInline(1);
    }
    if (Paths.Num() > 0 || Folder.IsEmpty())
    {
        return Paths;
    }
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Folder));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, USoundWave::StaticClass());
    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
    OutFound = Assets.Num();
    for (int32 Index = 0; Index < Assets.Num() && Index < 500; ++Index)
    {
        Paths.Add(Assets[Index].PackageName.ToString());
    }
    return Paths;
}
} // namespace

TSharedPtr<FJsonObject> HandleLoudnessActions(const FString& SubAction, const TSharedPtr<FJsonObject>& Params, TSharedPtr<FJsonObject> Response)
{
    if (SubAction == TEXT("set_sound_volume"))
    {
        return SetSoundVolume(Params, Response); // McpAudioVolume.cpp
    }
    const bool bNormalize = SubAction == TEXT("normalize_loudness");
    if (!bNormalize && SubAction != TEXT("measure_loudness"))
    {
        return nullptr;
    }
    double Target = 0.0;
    if (bNormalize && !Params->TryGetNumberField(TEXT("targetLufs"), Target))
    {
        return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), TEXT("targetLufs is the loudness each wave should play at (-23 is broadcast, -14 to -16 streaming and games)."));
    }
    TArray<FLoudnessRow> Rows;
    int32 Found = 0;
    const TArray<FString> Waves = WavesToMeasure(Params, Found);
    if (McpHandlerUtils::GetStringArrayField(Params, TEXT("soundPaths")).Num() > 64)
    {
        return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), TEXT("soundPaths names at most 64 Sound Waves; give path for a folder of them."));
    }
    for (const FString& Path : Waves)
    {
        // A restricted caller measures and changes only waves inside its paths (a folder's are each checked).
        if (!McpCapabilityPrincipal::ActiveRequestPermitsPath(FPackageName::ObjectPathToPackageName(Path)))
        {
            return McpHandlerUtils::BuildErrorResponse(TEXT("PATH_NOT_PERMITTED"), FString::Printf(TEXT("%s is outside this caller's paths. Nothing was measured or changed."), *Path));
        }
        USoundWave* Wave = LoadAudioAsset<USoundWave>(Path);
        if (!Wave)
        {
            return McpHandlerUtils::BuildErrorResponse(TEXT("ASSET_NOT_FOUND"), FString::Printf(TEXT("%s is not a Sound Wave (a Sound Cue mixes several: "
                "measure the waves it plays). Nothing was measured or changed."), *Path));
        }
        if (bNormalize && McpSafeOperations::IsEngineContentPackage(Wave->GetOutermost()->GetName()))
        {
            return McpHandlerUtils::BuildErrorResponse(TEXT("ENGINE_CONTENT"), FString::Printf(TEXT("%s is engine content, which is never changed: "
                "duplicate it into /Game first. Nothing was changed."), *Wave->GetPathName()));
        }
        Rows.Add(LoudnessOfWave(Wave));
    }
    if (Rows.Num() == 0)
    {
        return McpHandlerUtils::BuildErrorResponse(TEXT("INVALID_ARGUMENT"), TEXT("soundPaths names the Sound Waves to measure (1-64), or path a folder of them."));
    }
    if (bNormalize)
    {
        TArray<UObject*> Changed;
        for (const FLoudnessRow& Row : Rows)
        {
            if (Row.Lufs.IsSet())
            {
                Changed.Add(Row.Wave);
            }
        }
        const FMcpScopedEditorTransaction Transaction(NSLOCTEXT("McpLoudness", "Normalize", "Normalize Loudness"), EMcpMutationDurability::EditorStateOnly, Changed);
        for (UObject* Object : Changed)
        {
            USoundWave* Wave = CastChecked<USoundWave>(Object);
            const FLoudnessRow& Row = *Rows.FindByPredicate([Wave](const FLoudnessRow& Each) { return Each.Wave == Wave; });
            Wave->Modify();
            Wave->Volume = float(FMath::Pow(10.0, (Target - Row.Lufs.GetValue()) / 20.0));
            Wave->PostEditChange();
        }
        Transaction.DescribeInto(Response);
    }
    // What a measurement is judged against: EBU R128's -1 dBTP ceiling unless maxTruePeakDb says otherwise, and on
    // measure_loudness the loudness targetLufs gives, within toleranceLu.
    FLoudnessLimits Limits;
    Limits.bSave = GetJsonBoolField(Params, TEXT("save"), true);
    Limits.bNormalize = bNormalize;
    Params->TryGetNumberField(TEXT("maxTruePeakDb"), Limits.MaxTruePeakDb);
    Params->TryGetNumberField(TEXT("toleranceLu"), Limits.ToleranceLu);
    Limits.bTarget = !bNormalize && Params->TryGetNumberField(TEXT("targetLufs"), Target);
    Limits.TargetLufs = Target;
    FString Error;
    if (!ReportLoudness(Rows, Limits, Response, Error))
    {
        return McpHandlerUtils::BuildErrorResponse(TEXT("INTERNAL_ERROR"), Error);
    }
    if (Found > Waves.Num())
    {
        // A folder of more than 500: the first 500 were measured (and normalized), the rest left as they were.
        Response->SetNumberField(TEXT("wavesFound"), Found);
        Response->SetBoolField(TEXT("truncated"), true);
        Response->SetStringField(TEXT("message"), FString::Printf(TEXT("%s Only the first %d of the %d Sound Waves under path were taken: name a narrower folder for the rest."),
            *Response->GetStringField(TEXT("message")), Waves.Num(), Found));
    }
    Response->SetBoolField(TEXT("success"), true);
    return Response;
}
} // namespace McpAudioAuthoring
