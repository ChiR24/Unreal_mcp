#pragma once

#include "CoreMinimal.h"

class FMcpCapabilityStore;
struct FMcpCapabilityRecord;

// The dense half of search's hybrid retrieval (McpSearchRerank.cpp): every record of the catalog encoded once by the
// BERT encoder (McpDenseEncoder.h) from its text (DocText), the request encoded at search time, and their cosine a
// ranking feature beside BM25 and the match rules (hybrid lexical and dense retrieval: Karpukhin et al., EMNLP 2020;
// Chen et al., "Out-of-Domain Semantics to the Rescue", 2022). Records are encoded on a background thread when the
// MCP server starts (Warm), at most a few minutes on first start, and kept under Saved/EngineWire/Search keyed by the encoder and
// each record's text, so a later start reads them back; until every record is encoded, search ranks lexically, and
// says so (search's ranking field).
namespace McpDenseSearch
{
/** The prefix bge-small-en-v1.5 takes on a request (not on the records): its retrieval instruction. */
extern const TCHAR* const QueryInstruction;
/** Tokens a record's text is cut to: the encoder's 512 positions. */
constexpr int32 MaxDocTokens = 512;
/** Tokens a request is cut to. */
constexpr int32 MaxQueryTokens = 128;

/** A record's text as the encoder reads it: its action's words, its aliases' action words, its topics, the first 300
 *  characters of its summary and its whenToUse, joined by ". " (the reference vectors of McpDenseSearchTests.cpp come from this text). */
FString DocText(const FMcpCapabilityRecord& Record);

/** Starts loading the encoder and encoding Store's records on a background thread, once (later calls do nothing). Then
 *  runs on that thread after it, whether or not the encoder loaded. */
void Warm(const FMcpCapabilityStore& Store, TFunction<void()> Then = nullptr);
/** Stops the warm-up at its next record and waits for it to end (the module's shutdown); search ranks lexically after. */
void Shutdown();

enum class EState : uint8 { Off, Warming, Ready, Failed };
/** Where the dense half stands, and why when it failed (no encoder file, a file that does not load). */
EState GetState(FString* OutDetail = nullptr);

/** The cosine of the request to each of Records (the same order), when the dense half is ready: false and nothing
 *  otherwise. A record not encoded (an extension joined after warm-up) is 0. */
bool Similarities(const FString& Query, const TArray<FMcpCapabilityRecord>& Records, TArray<float>& OutCosines);

/** The request's own vector, for the tests (empty when the encoder is not loaded). */
TArray<float> EncodeQuery(const FString& Query);
/** Any text's vector and token ids, as the encoder makes them (no instruction prefix), for the tests. */
TArray<float> EncodeText(const FString& Text, TArray<int32>* OutIds = nullptr);
/** Waits up to Seconds for the warm-up to end (the tests): true once ready. */
bool WaitUntilReady(double Seconds);
} // namespace McpDenseSearch
