// Copyright (c) 2025 EngineWire Contributors

// The timing an adaptive score was compiled with, kept with its asset: compile_adaptive_music writes the meter, the
// quantum (as the request named it and in beats), the tempo and the quantum's seconds into the asset's package metadata
// (where the engine keeps an asset's editor-only notes, saved with it; McpAssetStructsSeed keeps its seed there too),
// and play_adaptive_music reads them back, so the Quartz clock gets the bars and quanta the graph's clock was built for
// whatever the call asks.

#include "Domains/Audio/Music/McpMusicSteps.h"

#if MCP_HAS_MUSIC_GRAPH
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

namespace McpMusicSteps
{
namespace
{
const TCHAR* const TimingKey = TEXT("EngineWire.AdaptiveMusic.Timing");
const TCHAR* const QuantumFields[] = {TEXT("beatsPerBar"), TEXT("quantum"), TEXT("phraseBars")};

// The package metadata as one reference: an FMetaData from 5.6, a UMetaData object before.
#if MCP_HAS_PACKAGE_METADATA_STRUCT
FMetaData& MetaOf(const UObject& Asset)
{
    return Asset.GetOutermost()->GetMetaData();
}
#else
UMetaData& MetaOf(const UObject& Asset)
{
    return *Asset.GetOutermost()->GetMetaData();
}
#endif

// What KeepTiming wrote, or null when the asset holds none (or something that does not read).
TSharedPtr<FJsonObject> Kept(const UMetaSoundSource& Sound)
{
    TSharedPtr<FJsonObject> Out;
    if (!MetaOf(Sound).HasValue(&Sound, TimingKey))
    {
        return Out;
    }
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(MetaOf(Sound).GetValue(&Sound, TimingKey));
    if (!FJsonSerializer::Deserialize(Reader, Out) || !Out.IsValid() || !Out->HasTypedField<EJson::Number>(TEXT("quantumSeconds")))
    {
        Out.Reset();
    }
    return Out;
}
} // namespace

void KeepTiming(UMetaSoundSource& Sound, const TSharedPtr<FJsonObject>& Payload, const McpMusicScore::FScore& Score)
{
    FString Quantum = TEXT("bar");
    double PhraseBars = 4.0;
    Payload->TryGetStringField(TEXT("quantum"), Quantum);
    Payload->TryGetNumberField(TEXT("phraseBars"), PhraseBars);
    const TSharedRef<FJsonObject> Timing = MakeShared<FJsonObject>();
    Timing->SetNumberField(TEXT("beatsPerBar"), Score.BeatsPerBar);
    Timing->SetStringField(TEXT("quantum"), Quantum.ToLower());
    Timing->SetNumberField(TEXT("phraseBars"), FMath::Clamp(int32(PhraseBars), 1, 64));
    Timing->SetNumberField(TEXT("quantumBeats"), Score.QuantumBeats);
    Timing->SetNumberField(TEXT("bpm"), Score.Bpm());
    Timing->SetNumberField(TEXT("quantumSeconds"), Score.QuantumSeconds());
    FString Text;
    const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
    FJsonSerializer::Serialize(Timing, Writer);
    MetaOf(Sound).SetValue(&Sound, TimingKey, *Text);
}

bool PlayTiming(const UMetaSoundSource& Sound, const TSharedPtr<FJsonObject>& Payload, double PeriodS, McpMusicScore::FScore& Score, FString& OutError)
{
    const TSharedPtr<FJsonObject> Timing = Kept(Sound);
    if (!Timing.IsValid())
    {
        return ReadQuantum(Payload, Score, OutError);
    }
    // What the call names over what was compiled: a field it leaves out is the score's own.
    const TSharedRef<FJsonObject> Asked = MakeShared<FJsonObject>();
    for (const TCHAR* Field : QuantumFields)
    {
        const TSharedPtr<FJsonValue> Value = Payload->HasField(Field) ? Payload->TryGetField(Field) : Timing->TryGetField(Field);
        if (Value.IsValid())
        {
            Asked->SetField(Field, Value);
        }
    }
    McpMusicScore::FScore Compiled;
    if (!ReadQuantum(Timing, Compiled, OutError) || !ReadQuantum(Asked, Score, OutError))
    {
        return false;
    }
    const double QuantumS = Timing->GetNumberField(TEXT("quantumSeconds"));
    if (Score.BeatsPerBar != Compiled.BeatsPerBar || Score.QuantumBeats != Compiled.QuantumBeats)
    {
        OutError = FString::Printf(TEXT("%s was compiled in %d with %d-beat quanta (%.3f BPM); beatsPerBar, quantum and phraseBars, when given, must name that timing, "
                                        "and this call asks for %d with %d-beat quanta. Leave them out to play it as compiled, or compile it again."),
                                   *Sound.GetName(), Compiled.BeatsPerBar, Compiled.QuantumBeats, Timing->GetNumberField(TEXT("bpm")), Score.BeatsPerBar, Score.QuantumBeats);
        return false;
    }
    // The graph's clock ticks the quantum it was written with (a float): one that ticks another (edited, or undone in the
    // editor since) no longer has the timing that was kept.
    if (!FMath::IsNearlyEqual(double(float(QuantumS)), double(float(PeriodS)), 1e-6 * FMath::Max(QuantumS, 1e-3)))
    {
        OutError = FString::Printf(TEXT("%s's clock ticks every %.6f s, not the %.6f s quantum it was compiled with (%d beats at %.3f BPM): its graph changed since. Compile it again."),
                                   *Sound.GetName(), PeriodS, QuantumS, Compiled.QuantumBeats, Timing->GetNumberField(TEXT("bpm")));
        return false;
    }
    return true;
}
} // namespace McpMusicSteps
#endif
