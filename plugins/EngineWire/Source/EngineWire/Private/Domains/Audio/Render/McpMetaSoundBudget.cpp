// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Render/McpMetaSoundBudget.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "AudioCompressionSettingsUtils.h"
#include "AudioStreamingCache.h"
#include "Sound/SoundWave.h"

namespace McpMetaSoundRender
{
namespace
{
double MiB(uint64 Bytes) { return double(Bytes) / (1024.0 * 1024.0); }
} // namespace

int64 HeldBytes(const FJob& Job)
{
    return int64(FMath::Max(Job.Frames, 0)) * (Job.Channels > 1 ? 2 : 1) * int64(sizeof(float));
}

bool FitsBudget(int64 Taken, int64 Bytes)
{
    return Taken == 0 || Taken + Bytes <= HeldBudget;
}

FStreamed StreamedOf(const TArray<FVoice>& Voices, TSet<const USoundWave*>& Seen)
{
    FStreamed Out;
    for (const FVoice& Voice : Voices)
    {
        for (const FWaveAudio& Each : Voice.Audio)
        {
            USoundWave* Wave = Each.Wave.Get();
            // A wave that is not streamed holds its audio in its own resource, not in the cache.
            if (!Wave || Wave->IsCompiling() || !Wave->IsStreaming() || Seen.Contains(Wave))
            {
                continue;
            }
            Seen.Add(Wave);
            const uint32 Count = Wave->GetNumChunks();
            for (uint32 Index = 1; Index < Count; ++Index)
            {
                Out.Bytes += Wave->GetSizeOfChunk(Index);
                ++Out.Chunks;
            }
        }
    }
    return Out;
}

FStreamed StreamCache()
{
    const FCachedAudioStreamingManagerParams Cache = FPlatformCompressionUtilities::BuildCachedStreamingManagerParams();
    FStreamed Out;
    if (Cache.Caches.Num() > 0)
    {
        Out.Bytes = Cache.Caches[0].MaxMemoryInBytes;
        Out.Chunks = Cache.Caches[0].NumElements;
    }
    return Out;
}

bool FitsStreamCache(const FStreamed& Taken, const FStreamed& Need, const FStreamed& Cache)
{
    // mcp-cap: bound streamedAudio (running batches share the stream cache; a batch waits for room, refused only alone)
    return Taken.Chunks == 0 || (Taken.Bytes + Need.Bytes <= Cache.Bytes && Taken.Chunks + Need.Chunks <= Cache.Chunks);
}

FString StreamCacheError(const FStreamed& Need, const FStreamed& Cache)
{
    // mcp-cap: reported streamedAudio (a render holds every streamed chunk of the waves it plays; the cache bounds them)
    if (Need.Bytes <= Cache.Bytes && Need.Chunks <= Cache.Chunks)
    {
        return FString();
    }
    return FString::Printf(TEXT("The Sound Waves this render plays hold %.1f MiB of streamed audio in %lld chunks, more than the audio stream cache holds at once (%.1f MiB, %lld chunks): ")
                           TEXT("a Wave Player plays silence for a chunk not in memory, so every chunk must be held before the render starts. Raise the stream cache's size ")
                           TEXT("(Project Settings > Platforms > Audio > Cache Size), or play shorter or fewer waves."),
                           MiB(Need.Bytes), static_cast<int64>(Need.Chunks), MiB(Cache.Bytes), static_cast<int64>(Cache.Chunks));
}

bool CacheHolds(const TArray<FVoice>& Voices, FString& OutError)
{
    TSet<const USoundWave*> Seen;
    const bool bWaiting = Voices.ContainsByPredicate([](const FVoice& Voice) { return !Voice.Generator.IsValid(); });
    OutError = bWaiting ? StreamCacheError(StreamedOf(Voices, Seen), StreamCache()) : FString();
    return OutError.IsEmpty();
}

FString StreamCacheShared(const FVoice& Voice, const FStreamed& Taken, const FStreamed& Cache)
{
    const FWaveAudio* Missing = Voice.Audio.FindByPredicate([](const FWaveAudio& Each) { return !Each.bIn; });
    if (Voice.Generator.IsValid() || !Missing || Missing->Wave->IsCompiling())
    {
        return FString();
    }
    if (Taken.Chunks == 0)
    {
        return TEXT(" No other render held any of the audio stream cache: streamed sounds the editor plays may have filled it.");
    }
    return FString::Printf(TEXT(" Other renders running beside it held %.1f MiB of the audio stream cache's %.1f MiB (%lld of its %lld chunks), and streamed sounds the editor plays hold more."),
                           MiB(Taken.Bytes), MiB(Cache.Bytes), static_cast<int64>(Taken.Chunks), static_cast<int64>(Cache.Chunks));
}
} // namespace McpMetaSoundRender
#endif
