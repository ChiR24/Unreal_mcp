// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpMetaSoundRenderAssets.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Algo/AllOf.h"
#include "AudioCompressionSettingsUtils.h"
#include "AudioStreamingCache.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "MetasoundDocumentInterface.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace McpMetaSoundRender
{
namespace
{
// A wave's chunks in the audio stream cache, each asked for as its decoder asks (not waiting, for playback): a handle
// that holds the chunk in memory once it is in, an empty one (its load started or under way) before. 5.8 keys the
// cache by the wave's data; earlier engines by its proxy, an overload 5.8 deprecates and answers nothing to.
struct FStreamedChunks
{
#if MCP_HAS_AUDIO_CHUNK_BY_WAVE_DATA
    explicit FStreamedChunks(USoundWave& Wave) : Key(Wave.GetSoundWaveProxy()->GetSoundWaveDataRef()) {}
    TSharedRef<const FSoundWaveData> Key;
#else
    explicit FStreamedChunks(USoundWave& Wave) : Key(Wave.CreateSoundWaveProxy()) {}
    FSoundWaveProxyPtr Key;
#endif
    FAudioChunkHandle Ask(int32 Index) const
    {
        return IStreamingManager::Get().GetAudioStreamingManager().GetLoadedChunk(Key, uint32(Index), false, true);
    }
};

// The Sound Waves Graph's reflected properties reach (its document's literals among them), and those of each MetaSound
// graph it references, every graph walked once.
void GraphWaves(UObject& Graph, TSet<UObject*>& Seen, TArray<USoundWave*>& Out)
{
    bool bSeen = false;
    Seen.Add(&Graph, &bSeen);
    if (bSeen)
    {
        return;
    }
    TArray<UObject*> Referenced;
    FReferenceFinder Finder(Referenced, nullptr, false, true, false, true);
    Finder.FindReferences(&Graph);
    for (UObject* Each : Referenced)
    {
        if (USoundWave* Wave = Cast<USoundWave>(Each))
        {
            Out.Add(Wave);
        }
        else if (Each && Each->GetClass()->ImplementsInterface(UMetaSoundDocumentInterface::StaticClass()))
        {
            GraphWaves(*Each, Seen, Out);
        }
    }
}

// Whether the streamed chunks of every wave whose audio is built fit the audio stream cache at once, in bytes and in
// chunks: a Wave Player never waits for a chunk (it plays silence in its place), so a render holds every chunk of the
// waves it plays before it starts, and one whose waves the cache cannot hold together could never start. Refused at
// once, naming the sizes, rather than after the 30 s a render waits for its waves. A wave still being built is counted
// on the round that finds it built.
bool FitsStreamCache(const TArray<FWaveAudio>& Waves, FString& OutError)
{
    uint64 Bytes = 0;
    int64 Chunks = 0;
    for (const FWaveAudio& Each : Waves)
    {
        USoundWave& Wave = *Each.Wave;
        if (Wave.IsCompiling() || !Wave.IsStreaming())
        {
            continue;
        }
        const uint32 Count = Wave.GetNumChunks();
        for (uint32 Index = 1; Index < Count; ++Index)
        {
            Bytes += Wave.GetSizeOfChunk(Index);
            ++Chunks;
        }
    }
    const FCachedAudioStreamingManagerParams Cache = FPlatformCompressionUtilities::BuildCachedStreamingManagerParams();
    const uint64 CacheBytes = Cache.Caches.Num() > 0 ? Cache.Caches[0].MaxMemoryInBytes : 0;
    const int64 CacheChunks = Cache.Caches.Num() > 0 ? Cache.Caches[0].NumElements : 0;
    // mcp-cap: reported streamedAudio (a render holds every streamed chunk of the waves it plays; the cache bounds them)
    if (Bytes <= CacheBytes && Chunks <= CacheChunks)
    {
        return true;
    }
    OutError = FString::Printf(TEXT("The Sound Waves this render plays hold %.1f MiB of streamed audio in %lld chunks, more than the audio stream cache holds at once (%.1f MiB, %lld chunks): ")
                               TEXT("a Wave Player plays silence for a chunk not in memory, so every chunk must be held before the render starts. Raise the stream cache's size ")
                               TEXT("(Project Settings > Platforms > Audio > Cache Size), or play shorter or fewer waves."),
                               double(Bytes) / (1024.0 * 1024.0), static_cast<int64>(Chunks), double(CacheBytes) / (1024.0 * 1024.0), static_cast<int64>(CacheChunks));
    return false;
}

EWavesIn AskWave(FWaveAudio& Each, FString& OutError)
{
    USoundWave& Wave = *Each.Wave;
    if (Each.bIn)
    {
        return EWavesIn::In;
    }
    // A wave just imported or edited builds its platform data on a task (the editor finishes it on a later tick); its
    // chunks are not known before, and asking for them would wait for the build.
    if (Wave.IsCompiling())
    {
        return EWavesIn::Waiting;
    }
    if (!Wave.IsStreaming())
    {
        Each.bIn = Wave.GetResourceSize() > 0 || Wave.InitAudioResource(Wave.GetRuntimeFormat());
        OutError = Each.bIn ? FString() : FString::Printf(TEXT("The Sound Wave %s has no %s audio to play."), *Wave.GetPathName(), *Wave.GetRuntimeFormat().ToString());
        return Each.bIn ? EWavesIn::In : EWavesIn::Failed;
    }
    const int32 Count = int32(Wave.GetNumChunks());
    if (Count == 0)
    {
        OutError = FString::Printf(TEXT("The Sound Wave %s has no streamed audio built to play."), *Wave.GetPathName());
        return EWavesIn::Failed;
    }
    Each.Chunks.SetNum(Count);
    const FStreamedChunks Cache(Wave);
    bool bAll = true;
    for (int32 Index = 1; Index < Count; ++Index)
    {
        if (!Each.Chunks[Index].IsValid())
        {
            Each.Chunks[Index] = Cache.Ask(Index);
        }
        bAll = bAll && Each.Chunks[Index].IsValid();
    }
    Each.bIn = bAll;
    return bAll ? EWavesIn::In : EWavesIn::Waiting;
}

// The waves Job plays (PlayedWaves), and in OutGraphs its graph and every MetaSound graph that graph references.
TArray<USoundWave*> Played(const FJob& Job, TSet<UObject*>& OutGraphs)
{
    TArray<USoundWave*> Out = Job.Waves;
    if (Job.Sound)
    {
        GraphWaves(*Job.Sound, OutGraphs, Out);
    }
    for (const FAudioParameter& Parameter : Job.Parameters)
    {
        Out.Add(Cast<USoundWave>(Parameter.ObjectParam));
        for (UObject* Each : Parameter.ArrayObjectParam)
        {
            Out.Add(Cast<USoundWave>(Each));
        }
    }
    return Out;
}
} // namespace

TArray<USoundWave*> PlayedWaves(const FJob& Job)
{
    TSet<UObject*> Graphs;
    return Played(Job, Graphs);
}

bool Reachable(const FJob& Job)
{
    TSet<UObject*> Graphs;
    const TArray<USoundWave*> Waves = Played(Job, Graphs);
    for (const FAudioParameter& Parameter : Job.Parameters)
    {
        Graphs.Add(Parameter.ObjectParam.Get());
        for (UObject* Each : Parameter.ArrayObjectParam)
        {
            Graphs.Add(Each);
        }
    }
    const auto Reached = [](const UObject* Each) { return McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Each); };
    return Algo::AllOf(Graphs, Reached) && Algo::AllOf(Waves, Reached);
}

TArray<FWaveAudio> WaveAudio(const TArray<USoundWave*>& Waves)
{
    TArray<FWaveAudio> Out;
    for (USoundWave* Wave : Waves)
    {
        if (Wave && !Out.ContainsByPredicate([Wave](const FWaveAudio& Each) { return Each.Wave.Get() == Wave; }))
        {
            Out.AddDefaulted_GetRef().Wave.Reset(Wave);
        }
    }
    return Out;
}

EWavesIn AskWaves(TArray<FWaveAudio>& Waves, FString& OutError)
{
    if (!FitsStreamCache(Waves, OutError))
    {
        return EWavesIn::Failed;
    }
    // Every wave asked each round, so their loads run side by side.
    EWavesIn All = EWavesIn::In;
    for (FWaveAudio& Each : Waves)
    {
        const EWavesIn In = AskWave(Each, OutError);
        if (In == EWavesIn::Failed)
        {
            return In;
        }
        All = In == EWavesIn::Waiting ? In : All;
    }
    return All;
}

FString WavesMissing(const TArray<FWaveAudio>& Waves)
{
    for (const FWaveAudio& Each : Waves)
    {
        if (Each.bIn)
        {
            continue;
        }
        const FString Path = Each.Wave->GetPathName();
        if (Each.Wave->IsCompiling())
        {
            return FString::Printf(TEXT("The Sound Wave %s was still being built after 30 s."), *Path);
        }
        int32 Held = 0;
        for (int32 Index = 1; Index < Each.Chunks.Num(); ++Index)
        {
            Held += Each.Chunks[Index].IsValid() ? 1 : 0;
        }
        return FString::Printf(TEXT("The Sound Wave %s was not in memory within 30 s: %d of its %d streamed chunks had loaded (the audio stream cache may be too small to hold them)."), *Path,
                               Held, FMath::Max(0, Each.Chunks.Num() - 1));
    }
    return FString();
}

UMetaSoundSource* MakeProbe(const TCHAR* BaseName, const UMetaSoundSource* Like)
{
    UPackage* Transient = GetTransientPackage();
    UMetaSoundSource* Probe = NewObject<UMetaSoundSource>(Transient, MakeUniqueObjectName(Transient, UMetaSoundSource::StaticClass(), FName(BaseName)), RF_Transient);
    // Like's operator settings, by name: an engine whose source lacks one has no such setting to copy.
    static const TCHAR* const Settings[] = {TEXT("QualitySetting"), TEXT("QualitySettingGuid"), TEXT("BlockRateOverride"), TEXT("SampleRateOverride")};
    for (const TCHAR* Setting : Settings)
    {
        if (const FProperty* Property = Like ? UMetaSoundSource::StaticClass()->FindPropertyByName(FName(Setting)) : nullptr)
        {
            Property->CopyCompleteValue_InContainer(Probe, Like);
        }
    }
    TScriptInterface<IMetaSoundDocumentInterface> Document(Probe);
    FMetaSoundFrontendDocumentBuilder Initial(Document);
    Initial.InitDocument();
    return Probe;
}

FRates RatesOf(const UMetaSoundSource& Sound, double SampleRate)
{
    const Metasound::FOperatorSettings Settings = Sound.GetOperatorSettings(Metasound::FSampleRate(SampleRate));
    FRates Out;
    Out.SampleRate = int32(Settings.GetSampleRate());
    Out.BlockFrames = Settings.GetNumFramesPerBlock();
    return Out;
}
} // namespace McpMetaSoundRender
#endif
