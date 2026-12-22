// Dense retrieval for search (see the header).

#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/Dense/McpCrossEncoder.h"
#include "MCP/Gateway/Search/Dense/McpDenseCache.h"
#include "MCP/Gateway/Search/Dense/McpDenseEncoder.h"
#include "MCP/Gateway/Search/Dense/McpDenseTokenizer.h"
#include "Misc/Paths.h"

#include <atomic>

DEFINE_LOG_CATEGORY_STATIC(LogMcpDenseSearch, Log, All);

namespace McpDenseSearch
{
const TCHAR* const QueryInstruction = TEXT("Represent this sentence for searching relevant passages: ");

namespace
{
constexpr int32 MaxCachedQueries = 256;

struct FState
{
	FCriticalSection Lock;
	std::atomic<uint8> Phase{static_cast<uint8>(EState::Off)};
	FString Detail;
	FMcpDenseTokenizer Tokenizer;
	FMcpDenseEncoder Encoder;
	FString ModelHash;                       // the encoder file's MD5: a cache of another encoder is not read
	TMap<FString, TArray<float>> ById;       // each record's vector
	TMap<FString, TArray<float>> Queries;    // recent requests' vectors (a page of results asks again)
	TArray<FString> QueryOrder;
	bool bStarted = false;
	std::atomic<bool> bStop{false};          // set by Shutdown: the warm-up ends at the next record
	TFuture<void> Job;                       // the warm-up, waited on by Shutdown
};

FState& State()
{
	static FState S;
	return S;
}

FString ModelDir()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
	return Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Search"), TEXT("bge-small-en-v1.5")) : FString();
}

// words(): camel case split, lower case, underscores as spaces, then the runs of letters and digits joined by spaces.
FString Words(const FString& Text)
{
	FString Split;
	for (int32 At = 0; At < Text.Len(); ++At)
	{
		const TCHAR C = Text[At];
		if (At > 0 && FChar::IsUpper(C) && FChar::IsLower(Text[At - 1]) && Text[At - 1] < 128 && C < 128) Split.AppendChar(TEXT(' '));
		Split.AppendChar(C);
	}
	Split = Split.ToLower();
	FString Out;
	FString Run;
	for (const TCHAR C : Split)
	{
		if ((C >= TEXT('a') && C <= TEXT('z')) || (C >= TEXT('0') && C <= TEXT('9'))) { Run.AppendChar(C); continue; }
		if (!Run.IsEmpty()) { Out += Out.IsEmpty() ? Run : TEXT(" ") + Run; Run.Reset(); }
	}
	if (!Run.IsEmpty()) Out += Out.IsEmpty() ? Run : TEXT(" ") + Run;
	return Out;
}

void Fail(const FString& Why)
{
	FState& S = State();
	{
		FScopeLock Guard(&S.Lock);
		S.Detail = Why;
	}
	S.Phase = static_cast<uint8>(EState::Failed);
	UE_LOG(LogMcpDenseSearch, Warning, TEXT("Dense search is off: %s. Search ranks lexically."), *Why);
}

// The background warm-up: load, read the cache, encode what it lacks, write it back.
void Build(TArray<TPair<FString, FString>> Docs) // (record id, text)
{
	FState& S = State();
	const double Started = FPlatformTime::Seconds();
	const FString Dir = ModelDir();
	FString Error;
	if (Dir.IsEmpty())
	{
		Fail(TEXT("the EngineWire plugin's folder is not known"));
		return;
	}
	if (!S.Tokenizer.Load(FPaths::Combine(Dir, TEXT("vocab.txt")), Error))
	{
		Fail(Error);
		return;
	}
	if (!S.Encoder.Load(FPaths::Combine(Dir, TEXT("model.ewq8")), Error, &S.ModelHash))
	{
		Fail(Error);
		return;
	}
	TMap<FString, TArray<float>> ByText;
	McpDenseCache::Read(ByText, S.ModelHash, S.Encoder.Dimensions());
	const int32 Cached = ByText.Num();
	TArray<int32> Missing;
	for (int32 I = 0; I < Docs.Num(); ++I)
	{
		if (!ByText.Contains(McpDenseCache::Key(Docs[I].Value))) Missing.Add(I);
	}
	// One record a task: every core encodes its own, at background priority so the editor stays responsive.
	TArray<TArray<float>> Encoded;
	Encoded.SetNum(Missing.Num());
	ParallelFor(Missing.Num(), [&](int32 At)
	{
		if (S.bStop) return;
		Encoded[At] = S.Encoder.Encode(S.Tokenizer.Encode(Docs[Missing[At]].Value, MaxDocTokens), false);
	}, EParallelForFlags::BackgroundPriority | EParallelForFlags::Unbalanced);
	if (S.bStop) // shut down part way: nothing half-encoded is kept or written
	{
		S.Phase = static_cast<uint8>(EState::Off);
		return;
	}
	TMap<FString, TArray<float>> Kept; // only this catalog's texts are written back
	for (int32 At = 0; At < Missing.Num(); ++At) ByText.Add(McpDenseCache::Key(Docs[Missing[At]].Value), MoveTemp(Encoded[At]));
	TMap<FString, TArray<float>> ById;
	for (const TPair<FString, FString>& Doc : Docs)
	{
		const FString K = McpDenseCache::Key(Doc.Value);
		if (const TArray<float>* V = ByText.Find(K))
		{
			ById.Add(Doc.Key, *V);
			Kept.Add(K, *V);
		}
	}
	if (Missing.Num() > 0 || Kept.Num() != Cached) McpDenseCache::Write(Kept, S.ModelHash, S.Encoder.Dimensions());
	{
		FScopeLock Guard(&S.Lock);
		S.ById = MoveTemp(ById);
	}
	S.Phase = static_cast<uint8>(EState::Ready);
	McpCrossEncoder::OffReason(); // loads the cross-encoder here too, so the first long request does not wait for it
	UE_LOG(LogMcpDenseSearch, Log, TEXT("Dense search ready: %d records (%d encoded now, %d from the cache) in %.1f s."),
		Docs.Num(), Missing.Num(), Docs.Num() - Missing.Num(), FPlatformTime::Seconds() - Started);
}

TArray<float> QueryVector(const FString& Query)
{
	FState& S = State();
	{
		FScopeLock Guard(&S.Lock);
		if (const TArray<float>* Known = S.Queries.Find(Query)) return *Known;
	}
	TArray<float> V = S.Encoder.Encode(S.Tokenizer.Encode(FString(QueryInstruction) + Query, MaxQueryTokens));
	FScopeLock Guard(&S.Lock);
	if (S.QueryOrder.Num() >= MaxCachedQueries)
	{
		S.Queries.Remove(S.QueryOrder[0]);
		S.QueryOrder.RemoveAt(0);
	}
	S.Queries.Add(Query, V);
	S.QueryOrder.Add(Query);
	return V;
}
} // namespace

FString DocText(const FMcpCapabilityRecord& Record)
{
	const FString Act = Words(McpLastDottedSegment(Record.Id));
	TArray<FString> AliasWords;
	for (const FString& Alias : Record.Aliases)
	{
		const FString W = Words(McpLastDottedSegment(Alias));
		if (W != Act) AliasWords.AddUnique(W);
	}
	AliasWords.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
	TArray<FString> Parts = {Act, FString::Join(AliasWords, TEXT("; ")), FString::Join(Record.Topics, TEXT("; ")),
		Record.Summary.Left(300), FString::Join(Record.WhenToUse, TEXT(" "))};
	Parts.RemoveAll([](const FString& Part) { return Part.IsEmpty(); });
	return FString::Join(Parts, TEXT(". "));
}

void Warm(const FMcpCapabilityStore& Store, TFunction<void()> Then)
{
	FState& S = State();
	{
		FScopeLock Guard(&S.Lock);
		if (S.bStarted || !Store.IsReady()) return;
		S.bStarted = true;
	}
	S.Phase = static_cast<uint8>(EState::Warming);
	TArray<TPair<FString, FString>> Docs;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords()) Docs.Emplace(Record.Id, DocText(Record));
	TFuture<void> Job = Async(EAsyncExecution::Thread, [Docs = MoveTemp(Docs), Then = MoveTemp(Then)]() mutable
	{
		Build(MoveTemp(Docs));
		if (Then && !State().bStop) Then();
	});
	FScopeLock Guard(&S.Lock);
	S.Job = MoveTemp(Job);
}

void Shutdown()
{
	FState& S = State();
	S.bStop = true;
	TFuture<void> Job;
	{
		FScopeLock Guard(&S.Lock);
		Job = MoveTemp(S.Job);
	}
	if (Job.IsValid()) Job.Wait();
}

EState GetState(FString* OutDetail)
{
	FState& S = State();
	if (OutDetail)
	{
		FScopeLock Guard(&S.Lock);
		*OutDetail = S.Detail;
	}
	return static_cast<EState>(S.Phase.load());
}

bool Similarities(const FString& Query, const TArray<FMcpCapabilityRecord>& Records, TArray<float>& OutCosines)
{
	OutCosines.Reset();
	FState& S = State();
	if (GetState() != EState::Ready || Query.TrimStartAndEnd().IsEmpty()) return false;
	const TArray<float> Q = QueryVector(Query);
	if (Q.Num() == 0) return false;
	OutCosines.SetNumZeroed(Records.Num());
	FScopeLock Guard(&S.Lock);
	for (int32 I = 0; I < Records.Num(); ++I)
	{
		const TArray<float>* D = S.ById.Find(Records[I].Id);
		if (!D || D->Num() != Q.Num()) continue;
		float Dot = 0.f;
		for (int32 C = 0; C < Q.Num(); ++C) Dot += Q[C] * (*D)[C];
		OutCosines[I] = Dot;
	}
	return true;
}

TArray<float> EncodeQuery(const FString& Query)
{
	return GetState() == EState::Ready ? QueryVector(Query) : TArray<float>();
}

TArray<float> EncodeText(const FString& Text, TArray<int32>* OutIds)
{
	FState& S = State();
	if (GetState() != EState::Ready) return TArray<float>();
	const TArray<int32> Ids = S.Tokenizer.Encode(Text, MaxDocTokens);
	if (OutIds) *OutIds = Ids;
	return S.Encoder.Encode(Ids);
}

bool WaitUntilReady(double Seconds)
{
	const double Until = FPlatformTime::Seconds() + Seconds;
	while (GetState() == EState::Warming && FPlatformTime::Seconds() < Until) FPlatformProcess::Sleep(0.1f);
	return GetState() == EState::Ready;
}
} // namespace McpDenseSearch
