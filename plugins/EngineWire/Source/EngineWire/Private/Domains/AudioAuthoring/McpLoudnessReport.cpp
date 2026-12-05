// Copyright (c) 2025 EngineWire Contributors
//
// measure_loudness and normalize_loudness's report (McpLoudnessReport.h): each wave's numbers, and its fails as rule set
// loudness judges them.

#include "Domains/AudioAuthoring/McpLoudnessReport.h"

#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"

namespace McpAudioAuthoring
{
bool ReportLoudness(const TArray<FLoudnessRow>& Rows, const FLoudnessLimits& Limits, const TSharedPtr<FJsonObject>& Response, FString& OutError)
{
    using McpDatalog::FValue;
    McpDatalog::FFactSet Facts;
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        const FLoudnessRow& Row = Rows[Index];
        Facts.Add(TEXT("sound"), {FValue::Number(Index), FValue::Float(Row.TruePeakDb + LoudnessDb(Row.Wave->Volume)), FValue::Number(Row.ClippedRuns)});
        if (Row.Lufs.IsSet())
        {
            Facts.Add(TEXT("plays_at"), {FValue::Number(Index), FValue::Float(Row.Lufs.GetValue() + LoudnessDb(Row.Wave->Volume) - Limits.TargetLufs)});
        }
    }
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("max_true_peak")), FValue::Float(Limits.MaxTruePeakDb)});
    Facts.Add(TEXT("setting"), {FValue::Symbol(TEXT("tolerance")), FValue::Float(Limits.ToleranceLu)});
    if (Limits.bTarget)
    {
        Facts.Add(TEXT("targeted"), {});
    }
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("loudness"), Facts, Rules, OutError))
    {
        return false;
    }
    TArray<TArray<FString>> Kinds;
    Kinds.SetNum(Rows.Num());
    for (const TArray<FValue>& Fail : McpRuleSets::Sorted(Rules, TEXT("fail")))
    {
        Kinds[int32(Fail[0].Int)].Add(Fail[2].Text);
    }
    const int32 Failing = int32(McpRuleSets::FirstNumber(Rules, TEXT("failing"), 0));
    const bool bNormalize = Limits.bNormalize;
    const bool bSave = Limits.bSave;
    const double Target = Limits.TargetLufs;
    TArray<TSharedPtr<FJsonValue>> Sounds;
    int32 Measured = 0;
    double Lowest = TNumericLimits<double>::Max(), Highest = TNumericLimits<double>::Lowest();
    for (int32 Index = 0; Index < Rows.Num(); ++Index)
    {
        const FLoudnessRow& Row = Rows[Index];
        TSharedPtr<FJsonObject> Sound = MakeShared<FJsonObject>();
        Sound->SetStringField(TEXT("soundPath"), Row.Wave->GetPathName());
        Sound->SetNumberField(TEXT("peakDb"), McpRoundTo(Row.PeakDb, 10.0));
        Sound->SetNumberField(TEXT("volume"), McpRoundTo(Row.Wave->Volume, 1000.0));
        const double TruePeakAt = Row.TruePeakDb + LoudnessDb(Row.Wave->Volume);
        Sound->SetNumberField(TEXT("truePeakDb"), McpRoundTo(Row.TruePeakDb, 10.0));
        Sound->SetNumberField(TEXT("truePeakAtVolumeDb"), McpRoundTo(TruePeakAt, 10.0));
        Sound->SetNumberField(TEXT("clippedRuns"), Row.ClippedRuns);
        if (Row.RangeLu.IsSet())
        {
            Sound->SetNumberField(TEXT("loudnessRangeLu"), McpRoundTo(Row.RangeLu.GetValue(), 10.0));
        }
        const double Off = Row.Lufs.IsSet() ? Row.Lufs.GetValue() + LoudnessDb(Row.Wave->Volume) - Target : 0.0;
        TArray<FString> Fails;
        for (const FString& Kind : Kinds[Index])
        {
            Fails.Add(Kind == TEXT("true_peak_over") ? FString::Printf(TEXT("true_peak_over: %.1f dBTP at its volume, over %.1f"), TruePeakAt, Limits.MaxTruePeakDb)
                : Kind == TEXT("clipped") ? FString::Printf(TEXT("clipped: %d run(s) of samples flat at full scale"), Row.ClippedRuns)
                : FString::Printf(TEXT("%s: %.1f LU %s the target"), *Kind, FMath::Abs(Off), Off > 0 ? TEXT("over") : TEXT("under")));
        }
        Sound->SetArrayField(TEXT("fails"), McpHandlerUtils::ToJsonStringArray(Fails));
        if (Row.Lufs.IsSet())
        {
            const double PlaysAt = Row.Lufs.GetValue() + LoudnessDb(Row.Wave->Volume);
            Sound->SetNumberField(TEXT("lufs"), McpRoundTo(Row.Lufs.GetValue(), 10.0));
            Sound->SetNumberField(TEXT("playsAtLufs"), McpRoundTo(PlaysAt, 10.0));
            Sound->SetNumberField(TEXT("peakAtVolumeDb"), McpRoundTo(Row.PeakDb + LoudnessDb(Row.Wave->Volume), 10.0));
            ++Measured;
            Lowest = FMath::Min(Lowest, PlaysAt);
            Highest = FMath::Max(Highest, PlaysAt);
        }
        else
        {
            Sound->SetStringField(TEXT("note"), TEXT("silent, or under 400 ms of sound: no loudness, so its Volume is left as it was"));
        }
        if (bNormalize && Row.Lufs.IsSet())
        {
            Sound->SetBoolField(TEXT("saved"), SaveAudioAsset(Row.Wave, bSave) && bSave);
        }
        Sounds.Add(MakeShared<FJsonValueObject>(Sound));
    }
    Response->SetArrayField(TEXT("sounds"), Sounds);
    Response->SetNumberField(TEXT("failing"), Failing);
    Response->SetStringField(TEXT("verdict"), Failing > 0 ? TEXT("fail") : TEXT("pass"));
    if (Highest >= Lowest)
    {
        Response->SetNumberField(TEXT("spreadLu"), McpRoundTo(Highest - Lowest, 10.0));
    }
    if (!bNormalize)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Response);
    }
    Response->SetStringField(TEXT("message"), bNormalize
        ? FString::Printf(TEXT("Set the Volume of %d of %d Sound Wave(s) to play at %.1f LUFS."), Measured, Sounds.Num(), Target)
        : FString::Printf(TEXT("Measured %d Sound Wave(s); they play %.1f LU apart, and %d fail the checks."), Sounds.Num(), Highest >= Lowest ? Highest - Lowest : 0.0, Failing));
    return true;
}
} // namespace McpAudioAuthoring
