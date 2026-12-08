// Cross-encoder re-ranking for search (see the header).

#include "MCP/Gateway/Search/Dense/McpCrossEncoder.h"

#include "Async/ParallelFor.h"
#include "Interfaces/IPluginManager.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/Dense/McpDenseEncoder.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "MCP/Gateway/Search/Dense/McpDenseTokenizer.h"
#include "MCP/Gateway/Search/McpSearchRerank.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <cmath>

DEFINE_LOG_CATEGORY_STATIC(LogMcpCrossEncoder, Log, All);

namespace McpCrossEncoder
{
namespace
{
struct FModel
{
	FCriticalSection Lock;
	bool bTried = false;
	FString Off;
	FMcpDenseTokenizer Tokenizer;
	FMcpDenseEncoder Encoder;
	int32 Hidden = 0;
	TArray<float> PoolWeights; // Hidden x Hidden, a row per output
	TArray<float> PoolBias;
	TArray<float> ClassWeights;
	float ClassBias = 0.f;
	int32 Cls = 0;
	int32 Sep = 0;
};

FModel& Model()
{
	static FModel M;
	return M;
}

// The head file: `EWH1`, hidden size, the pooler's weights and bias, the classifier's weights and bias (float32), `END1`.
bool LoadHead(FModel& M, const FString& Path)
{
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.Num() < 8 || FMemory::Memcmp(Bytes.GetData(), "EWH1", 4) != 0) return false;
	int32 H = 0;
	FMemory::Memcpy(&H, Bytes.GetData() + 4, 4);
	const int64 Floats = static_cast<int64>(H) * H + 2ll * H + 1;
	if (H != M.Encoder.Dimensions() || Bytes.Num() != 8 + Floats * 4 + 4 || FMemory::Memcmp(Bytes.GetData() + Bytes.Num() - 4, "END1", 4) != 0) return false;
	const float* At = reinterpret_cast<const float*>(Bytes.GetData() + 8);
	M.PoolWeights.Append(At, H * H);
	M.PoolBias.Append(At + H * H, H);
	M.ClassWeights.Append(At + H * H + H, H);
	M.ClassBias = At[H * H + 2 * H];
	M.Hidden = H;
	return true;
}

// Loads the model once, on the first request that needs it; a model that does not load stays off.
FModel* Ready()
{
	FModel& M = Model();
	FScopeLock Guard(&M.Lock);
	if (!M.bTried)
	{
		M.bTried = true;
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
		const FString Dir = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Search"), TEXT("ms-marco-MiniLM-L-6-v2")) : FString();
		FString Error;
		if (Dir.IsEmpty())
		{
			M.Off = TEXT("the EngineWire plugin's folder is not known");
		}
		// Both models are uncased BERT and read the same WordPiece vocabulary; it ships once, beside the dense encoder.
		else if (!M.Tokenizer.Load(FPaths::Combine(Dir, TEXT(".."), TEXT("bge-small-en-v1.5"), TEXT("vocab.txt")), Error))
		{
			M.Off = Error;
		}
		else if (!M.Encoder.Load(FPaths::Combine(Dir, TEXT("model.ewq8")), Error))
		{
			M.Off = Error;
		}
		else if (!LoadHead(M, FPaths::Combine(Dir, TEXT("head.ewh"))))
		{
			M.Off = FString::Printf(TEXT("no classifier head of the encoder's size at %s"), *FPaths::Combine(Dir, TEXT("head.ewh")));
		}
		else
		{
			const TArray<int32> Frame = M.Tokenizer.Encode(FString(), 2);
			M.Cls = Frame[0];
			M.Sep = Frame.Last();
		}
		if (!M.Off.IsEmpty()) UE_LOG(LogMcpCrossEncoder, Warning, TEXT("Search's cross-encoder is off: %s. Search ranks by the hybrid ranking alone."), *M.Off);
	}
	return M.Off.IsEmpty() ? &M : nullptr;
}

// Text's word pieces, unframed.
TArray<int32> Pieces(const FModel& M, const FString& Text)
{
	TArray<int32> Ids = M.Tokenizer.Encode(Text, TNumericLimits<int32>::Max());
	return Ids.Num() >= 2 ? TArray<int32>(Ids.GetData() + 1, Ids.Num() - 2) : TArray<int32>();
}

void Pair(const FModel& M, const TArray<int32>& Request, const FString& Doc, TArray<int32>& OutIds, TArray<int32>& OutSegments)
{
	TArray<int32> A = Request;
	TArray<int32> B = Pieces(M, Doc);
	// Longest first, as the tokenizer it was trained with cuts a pair: the shorter side keeps what it can of an even
	// share, the longer side takes the rest.
	const int32 Budget = MaxPairTokens - 3;
	if (A.Num() + B.Num() > Budget)
	{
		TArray<int32>& Short = A.Num() > B.Num() ? B : A;
		TArray<int32>& Long = A.Num() > B.Num() ? A : B;
		int32 KeepShort = Short.Num();
		int32 KeepLong = KeepShort > Budget ? KeepShort : FMath::Max(KeepShort, Budget - KeepShort);
		if (KeepShort + KeepLong > Budget)
		{
			KeepShort = Budget / 2;
			KeepLong = KeepShort + Budget % 2;
		}
		Short.SetNum(FMath::Min(Short.Num(), KeepShort));
		Long.SetNum(FMath::Min(Long.Num(), KeepLong));
	}
	OutIds = {M.Cls};
	OutIds.Append(A);
	OutIds.Add(M.Sep);
	OutSegments.Init(0, OutIds.Num());
	OutIds.Append(B);
	OutIds.Add(M.Sep);
	OutSegments.SetNumZeroed(OutIds.Num());
	for (int32 At = A.Num() + 2; At < OutIds.Num(); ++At) OutSegments[At] = 1;
}

// z-scores of Values (population deviation), as the fusion was chosen with.
TArray<double> ZScores(const TArray<double>& Values)
{
	double Mean = 0.0;
	for (const double V : Values) Mean += V;
	Mean /= FMath::Max(1, Values.Num());
	double Var = 0.0;
	for (const double V : Values) Var += (V - Mean) * (V - Mean);
	const double Deviation = FMath::Sqrt(Var / FMath::Max(1, Values.Num())) + 1e-9;
	TArray<double> Out;
	for (const double V : Values) Out.Add((V - Mean) / Deviation);
	return Out;
}
} // namespace

bool PairIds(const FString& Request, const FString& Doc, TArray<int32>& OutIds, TArray<int32>& OutSegments)
{
	const FModel* M = Ready();
	if (!M) return false;
	Pair(*M, Pieces(*M, Request), Doc, OutIds, OutSegments);
	return true;
}

bool Score(const FString& Request, const TArray<FString>& Docs, TArray<float>& OutScores)
{
	OutScores.Reset();
	const FModel* M = Ready();
	if (!M) return false;
	const TArray<int32> Asked = Pieces(*M, Request);
	OutScores.SetNumZeroed(Docs.Num());
	// One pair a task, handed out one at a time as cores come free (pairs differ in length); each pair also spreads
	// its rows and heads over the cores, so cores whose pairs are done help with the last ones.
	ParallelFor(Docs.Num(), [&](int32 At)
	{
		TArray<int32> Ids;
		TArray<int32> Segments;
		Pair(*M, Asked, Docs[At], Ids, Segments);
		const TArray<float> Cls = M->Encoder.Cls(Ids, &Segments, true);
		const int32 H = M->Hidden;
		double Logit = M->ClassBias;
		for (int32 O = 0; O < H; ++O)
		{
			double Sum = M->PoolBias[O];
			const float* W = M->PoolWeights.GetData() + static_cast<int64>(O) * H;
			for (int32 C = 0; C < H; ++C) Sum += static_cast<double>(W[C]) * Cls[C];
			Logit += M->ClassWeights[O] * std::tanh(Sum);
		}
		OutScores[At] = static_cast<float>(Logit);
	}, EParallelForFlags::Unbalanced);
	return true;
}

void Fuse(const FString& Request, const TArray<FMcpCapabilityRecord>& Records, const TArray<FMcpRerankCandidate>& Candidates, TArray<double>& Raw)
{
	TArray<FString> Words;
	Request.ParseIntoArrayWS(Words);
	if (Words.Num() < MinRequestWords || Raw.Num() < 2 || Raw.Num() != Candidates.Num()) return;
	TArray<int32> Order;
	for (int32 At = 0; At < Raw.Num(); ++At) Order.Add(At);
	Order.StableSort([&Raw](int32 L, int32 R) { return Raw[L] > Raw[R]; });
	Order.SetNum(FMath::Min(Order.Num(), Rescored));
	TArray<FString> Docs;
	TArray<double> Hybrid;
	for (const int32 At : Order)
	{
		Docs.Add(McpDenseSearch::DocText(Records[Candidates[At].Record]));
		Hybrid.Add(Raw[At]);
	}
	// A ranking already sure of its first record is left as it is: over the development sets, reading the requests whose
	// first held SkipConfidence of the softmax over the rescored records with the cross-encoder too lost more picks than
	// it won, and skipping them spares most requests its cost.
	double Mass = 0.0;
	for (const double V : Hybrid) Mass += FMath::Exp(V - Hybrid[0]);
	if (1.0 / Mass >= SkipConfidence) return;
	TArray<float> Cross;
	if (!Score(Request, Docs, Cross)) return;
	const TArray<double> ZHybrid = ZScores(Hybrid);
	const TArray<double> ZCross = ZScores(TArray<double>(Cross));
	TArray<double> Fused;
	for (int32 At = 0; At < Order.Num(); ++At) Fused.Add(ZHybrid[At] + FusionWeight * ZCross[At]);
	const double Low = Hybrid.Last(); // the rescored values' span: below its floor ranks every record not rescored
	const double High = Hybrid[0];
	double FusedLow = Fused[0];
	double FusedHigh = Fused[0];
	for (const double V : Fused) { FusedLow = FMath::Min(FusedLow, V); FusedHigh = FMath::Max(FusedHigh, V); }
	if (FusedHigh - FusedLow <= 0.0 || High - Low <= 0.0) return;
	for (int32 At = 0; At < Order.Num(); ++At) Raw[Order[At]] = Low + (High - Low) * (Fused[At] - FusedLow) / (FusedHigh - FusedLow);
}

FString OffReason()
{
	const FModel* M = Ready();
	return M ? FString() : Model().Off;
}
} // namespace McpCrossEncoder
