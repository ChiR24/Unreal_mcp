// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Audio/Render/McpMetaSoundVoice.h"

#if MCP_HAS_GRAPH_IR_METASOUND
class USoundWave;

// What a batch takes while it runs besides its output (HeldBudget, McpMetaSoundRender.h): room in the audio stream
// cache. A render holds every streamed chunk of the waves it plays from the round it asks for them until it ends
// (McpMetaSoundRenderAssets.h), and the cache cannot drop a chunk a handle holds, so batches whose waves the cache
// cannot hold beside each other would each keep the other from loading until the 30 s a render waits for its waves.
// A batch's streamed audio (each wave once, however many of its jobs play it, and none of a wave a running batch holds
// already) is counted against the cache beside every running batch's: it runs only when it fits, or when no running
// batch holds any; one whose waves the cache cannot hold alone is refused, naming the sizes. Streamed sounds the
// editor itself plays take room this does not count: a render they crowd out says so when it gives up.
namespace McpMetaSoundRender
{
/** Streamed audio, in bytes and in chunks of the cache. */
struct FStreamed
{
    uint64 Bytes = 0;
    int64 Chunks = 0;
    FStreamed& operator+=(const FStreamed& Other)
    {
        Bytes += Other.Bytes;
        Chunks += Other.Chunks;
        return *this;
    }
};

/** The streamed chunks (all but the zeroth, the wave's own) of each wave the voices play that is built and streams and
 *  is not in Seen, each added to Seen: a wave still being built is counted on the round that finds it built. */
FStreamed StreamedOf(const TArray<FVoice>& Voices, TSet<const USoundWave*>& Seen);

/** What the audio stream cache holds at once. */
FStreamed StreamCache();

/** Whether a batch whose waves hold Need may run beside Taken, what the running batches hold: together they fit Cache,
 *  in bytes and in chunks, or nothing is taken (a batch the cache cannot hold alone is then refused: StreamCacheError). */
bool FitsStreamCache(const FStreamed& Taken, const FStreamed& Need, const FStreamed& Cache);

/** Why a batch whose waves hold Need could never start (more than Cache holds at once, with both sizes); empty when
 *  the cache holds it. */
FString StreamCacheError(const FStreamed& Need, const FStreamed& Cache);

/** While a voice of a batch still waits for its waves: false with OutError (StreamCacheError) when the streamed audio
 *  of the waves its voices play is more than the cache holds at once. Asked each round, so a wave still being built is
 *  counted once it is built. */
bool CacheHolds(const TArray<FVoice>& Voices, FString& OutError);

/** For a voice that gave up waiting for a wave's streamed chunks beside batches holding Taken: what they held of Cache,
 *  or that none held any (streamed sounds the editor plays may have filled it), starting with a space; empty when it
 *  waited for something else (its graph, or a wave still being built). */
FString StreamCacheShared(const FVoice& Voice, const FStreamed& Taken, const FStreamed& Cache);
} // namespace McpMetaSoundRender
#endif
