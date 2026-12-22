// The search ranking: candidate features and their learned weights (see the header).

#include "MCP/Gateway/Search/McpSearchRerank.h"

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchBm25.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/Dense/McpCrossEncoder.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "MCP/Gateway/Search/McpSearchIntent.h"

namespace
{
/** The score of the first candidate; a candidate's score is this times its share of the first one's. */
constexpr double McpRerankScoreScale = 1000000.0;

// One weight per EMcpRerankFeature. Fitted by a listwise softmax over labelled requests: the plain-phrasing probe
// (tests/eval/plain-probe.data.ts) and the plain-wording probe (tests/eval/wording-probe.data.ts). The weights are a
// measured fit, so a change to a feature or to the catalog's wording refits them rather than adjusting one by hand.
const double McpRerankWeights[McpRerankFeatureCount] = {
	2.548996, -0.092711, 1.273965, -1.231678, 2.402699, 0.776363, 0.301473, 0.001664, 1.266892,
	-1.266892, 0.834433, 0.123753, 2.496736, 0.351676, 2.129128, 1.694566, -0.119226, 0.0, 0.0,
};

// The same model with the dense features, fitted with the encoder's cosines on the same probes and on requests written
// for each capability from its summary and when-to-use lines alone (development set F, labelled with every capability
// that does the whole job). These rank a search of fewer than McpRerankDescribedWords words.
// (A cosine less the best one's would be no feature: the softmax over one request's candidates ignores a shift.)
const double McpRerankHybridWeights[McpRerankFeatureCount] = {
	1.410311, -0.043805, 0.882656, -1.494808, -0.144918, -0.385574, 0.565480, -0.097645, -0.294215,
	-0.800856, 0.134525, -0.067168, 2.509730, 3.402311, 2.120674, -0.911829, 0.518880, 8.393754, 2.564395,
};

// The weights of a request that describes what it wants (McpRerankDescribedWords words or more). Fitted on the same
// requests as one model of two kinds of request: weights every request takes plus an offset only described requests
// take, both under the same L2, so where described requests say little they keep to the shared ones; these are that
// model's described-request weights. They lean more on the encoder's cosine and less on the match rules. (That model's
// own weights for a few words ranked the agents' recorded searches worse than the weights above, which stay for them.)
const double McpRerankDescribedWeights[McpRerankFeatureCount] = {
	1.458803, -0.022433, 0.636694, -1.335074, -0.353366, -0.486705, 0.691838, -0.141823, -0.536352,
	-1.175724, 0.014144, -0.111880, 1.968057, 2.983036, 2.064177, -0.856240, 0.131292, 11.143447, 2.266140,
};

double Best(const TArray<double>& Values)
{
	double Top = 0.0;
	for (const double Value : Values) Top = FMath::Max(Top, Value);
	return Top > 0.0 ? Top : 1.0;
}

void Set(FMcpRerankCandidate& Candidate, EMcpRerankFeature Feature, double Value)
{
	Candidate.Features[static_cast<int32>(Feature)] = Value;
}
}

void McpSearchRerank(const FMcpSearchBm25Index& Index, const TArray<FMcpCapabilityRecord>& Records, const FString& LowerQuery,
	const TArray<FString>& ContentWords, TArray<FMcpRerankCandidate>& Candidates, const TArray<float>* DenseCosines,
	const bool bReread)
{
	const bool bDense = DenseCosines && DenseCosines->Num() == Records.Num();
	TArray<FString> RequestWords;
	McpSearchWords(LowerQuery, RequestWords);
	const double* Weights = !bDense ? McpRerankWeights
		: RequestWords.Num() >= McpRerankDescribedWords ? McpRerankDescribedWeights : McpRerankHybridWeights;
	const TArray<FMcpSearchBm25Record>& Indexed = Index.GetRecords();
	TArray<double> Totals;
	Totals.Reserve(Candidates.Num());
	for (const FMcpRerankCandidate& Candidate : Candidates) Totals.Add(Index.Score(Indexed[Candidate.Record], ContentWords, McpBm25FieldWeights));

	// Rank every in-scope record by BM25 (ties in catalog order) and by the match rules (ties in id order, as search
	// sorts them), before the records neither scores are dropped.
	TArray<int32> ByBm25;
	TArray<int32> ByRules;
	for (int32 At = 0; At < Candidates.Num(); ++At)
	{
		ByBm25.Add(At);
		if (Candidates[At].RuleScore != INDEX_NONE) ByRules.Add(At);
	}
	ByBm25.StableSort([&Totals](int32 L, int32 R) { return Totals[L] > Totals[R]; });
	ByRules.Sort([&Candidates, &Records](int32 L, int32 R)
	{
		if (Candidates[L].RuleScore != Candidates[R].RuleScore) return Candidates[L].RuleScore > Candidates[R].RuleScore;
		return Records[Candidates[L].Record].Id.Compare(Records[Candidates[R].Record].Id, ESearchCase::CaseSensitive) < 0;
	});
	TArray<int32> Bm25Rank;
	TArray<int32> RuleRank;
	Bm25Rank.SetNumZeroed(Candidates.Num());
	RuleRank.Init(INDEX_NONE, Candidates.Num());
	for (int32 Rank = 0; Rank < ByBm25.Num(); ++Rank) Bm25Rank[ByBm25[Rank]] = Rank;
	for (int32 Rank = 0; Rank < ByRules.Num(); ++Rank) RuleRank[ByRules[Rank]] = Rank;
	// The encoder's order over every in-scope record (ties in catalog order).
	TArray<int32> DenseRank;
	if (bDense)
	{
		TArray<int32> ByDense;
		for (int32 At = 0; At < Candidates.Num(); ++At) ByDense.Add(At);
		ByDense.StableSort([&](int32 L, int32 R) { return (*DenseCosines)[Candidates[L].Record] > (*DenseCosines)[Candidates[R].Record]; });
		DenseRank.SetNumZeroed(Candidates.Num());
		for (int32 Rank = 0; Rank < ByDense.Num(); ++Rank) DenseRank[ByDense[Rank]] = Rank;
	}
	const double RuleTop = ByRules.Num() > 0 ? Candidates[ByRules[0]].RuleScore : 0.0;
	const double RuleMargin = ByRules.Num() > 1 && RuleTop > 0.0 ? (RuleTop - Candidates[ByRules[1]].RuleScore) / RuleTop : 1.0;

	TArray<FMcpRerankCandidate> Kept;
	TArray<double> KeptTotals;
	TArray<int32> KeptBm25Rank;
	TArray<int32> KeptRuleRank;
	TArray<int32> KeptDenseRank;
	for (int32 At = 0; At < Candidates.Num(); ++At)
	{
		const bool bDenseFinds = bDense && DenseRank[At] < McpRerankDenseCandidates;
		if (Totals[At] <= 0.0 && Candidates[At].RuleScore == INDEX_NONE && !bDenseFinds) continue;
		Kept.Add(Candidates[At]);
		KeptTotals.Add(Totals[At]);
		KeptBm25Rank.Add(Bm25Rank[At]);
		KeptRuleRank.Add(RuleRank[At]);
		KeptDenseRank.Add(bDense ? DenseRank[At] : INDEX_NONE);
	}
	Candidates = MoveTemp(Kept);
	if (Candidates.Num() == 0) return;

	const double TopTotal = Best(KeptTotals);
	TArray<double> PerField[McpSearchFieldCount];
	double FieldTop[McpSearchFieldCount];
	for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
	{
		double Only[McpSearchFieldCount] = {};
		Only[Field] = 1.0;
		for (const FMcpRerankCandidate& Candidate : Candidates) PerField[Field].Add(Index.Score(Indexed[Candidate.Record], ContentWords, Only));
		FieldTop[Field] = Best(PerField[Field]);
	}
	const FString Intended = McpSearchIntendedEffect(LowerQuery);
	const bool bAsksRead = Intended == TEXT("read");
	const bool bAsksDelete = Intended == TEXT("destructive");
	double AskedIdf = 0.0;
	for (const FString& Word : ContentWords) AskedIdf += Index.Idf(Word);
	if (AskedIdf <= 0.0) AskedIdf = 1.0;

	TArray<double> Raw;
	for (int32 At = 0; At < Candidates.Num(); ++At)
	{
		FMcpRerankCandidate& Candidate = Candidates[At];
		const FMcpSearchBm25Record& Entry = Indexed[Candidate.Record];
		const FString& Effect = Records[Candidate.Record].Effect;
		const bool bReads = Effect == TEXT("read");
		const bool bDeletes = Effect == TEXT("destructive");
		Set(Candidate, EMcpRerankFeature::Bm25Share, KeptTotals[At] / TopTotal);
		Set(Candidate, EMcpRerankFeature::Bm25Rank, 1.0 / (1.0 + KeptBm25Rank[At]));
		Set(Candidate, EMcpRerankFeature::RuleRank, KeptRuleRank[At] == INDEX_NONE ? 0.0 : 1.0 / (1.0 + KeptRuleRank[At]));
		for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
		{
			Candidate.Features[static_cast<int32>(EMcpRerankFeature::NamesShare) + Field] = PerField[Field][At] / FieldTop[Field];
		}
		Set(Candidate, EMcpRerankFeature::ReadAskedRead, bAsksRead && bReads ? 1.0 : 0.0);
		Set(Candidate, EMcpRerankFeature::ReadAskedWrite, bAsksRead && !bReads ? 1.0 : 0.0);
		Set(Candidate, EMcpRerankFeature::DeleteAskedDelete, bAsksDelete && bDeletes ? 1.0 : 0.0);
		Set(Candidate, EMcpRerankFeature::DeleteUnasked, !bAsksDelete && bDeletes ? 1.0 : 0.0);
		Set(Candidate, EMcpRerankFeature::RuleShare, RuleTop > 0.0 && Candidate.RuleScore != INDEX_NONE ? Candidate.RuleScore / RuleTop : 0.0);
		Set(Candidate, EMcpRerankFeature::RuleMargin, KeptRuleRank[At] == 0 ? RuleMargin : 0.0);
		double HeldIdf = 0.0;
		int32 OwnAsked = 0;
		for (const FString& Word : ContentWords)
		{
			if (Entry.Words.Contains(Word)) HeldIdf += Index.Idf(Word);
			if (Entry.Own.Contains(Word)) ++OwnAsked;
		}
		Set(Candidate, EMcpRerankFeature::IdfCoverage, HeldIdf / AskedIdf);
		Set(Candidate, EMcpRerankFeature::OwnCoverage, Entry.Own.Num() > 0 ? static_cast<double>(OwnAsked) / Entry.Own.Num() : 0.0);
		Set(Candidate, EMcpRerankFeature::OwnCovered, Entry.Own.Num() > 0 && OwnAsked == Entry.Own.Num() ? 1.0 : 0.0);
		if (bDense)
		{
			const double Cosine = (*DenseCosines)[Candidate.Record];
			Set(Candidate, EMcpRerankFeature::DenseCosine, Cosine);
			Set(Candidate, EMcpRerankFeature::DenseRank, 1.0 / (1.0 + KeptDenseRank[At]));
		}
		double Sum = 0.0;
		for (int32 Feature = 0; Feature < McpRerankFeatureCount; ++Feature) Sum += Candidate.Features[Feature] * Weights[Feature];
		Raw.Add(Sum);
	}
	// The hybrid ranking's first few, read again by a cross-encoder beside the request (McpCrossEncoder.h).
	if (bDense && bReread) McpCrossEncoder::Fuse(LowerQuery, Records, Candidates, Raw);
	double Top = Raw[0];
	for (const double Value : Raw) Top = FMath::Max(Top, Value);
	for (int32 At = 0; At < Candidates.Num(); ++At)
	{
		Candidates[At].Score = FMath::FloorToInt(McpRerankScoreScale * FMath::Exp(Raw[At] - Top) + 0.5);
	}
}

bool McpSearchRankCandidates(const FMcpCapabilityStore& Store, const FString& LowerQuery, const TArray<FString>& AllWords,
	const TArray<FString>& ContentWords, TArray<FMcpRerankCandidate>& Candidates, const EMcpSearchRanking Ranking)
{
	const TArray<FMcpCapabilityRecord>& Records = Store.GetRecords();
	const bool bLeadIsAction = ContentWords.Num() >= 2 && McpSearchIsWholeAction(ContentWords[0], Store);
	const TArray<FMcpJoinedSpan> Spans = McpSearchJoinedSpans(LowerQuery, ContentWords);
	// Looked up once: finding a catalog's data keys it by every record's id (McpSearchPerCatalog.h).
	const TSet<FString>& GenericWords = McpSearchGenericWords(Store);
	for (FMcpRerankCandidate& Candidate : Candidates)
	{
		FMcpSearchMatch Match;
		if (McpSearchScoreRecord(Records[Candidate.Record], LowerQuery, AllWords, ContentWords, bLeadIsAction, GenericWords, Spans, Match))
		{
			Candidate.RuleScore = Match.Score;
		}
	}
	TArray<float> Cosines;
	bool bHybrid = false;
	if (Ranking != EMcpSearchRanking::Lexical)
	{
		McpDenseSearch::Warm(Store);
		bHybrid = McpDenseSearch::Similarities(LowerQuery, Records, Cosines);
	}
	McpSearchRerank(FMcpSearchBm25Index::Get(Store), Records, LowerQuery, ContentWords, Candidates, bHybrid ? &Cosines : nullptr,
		Ranking == EMcpSearchRanking::Reread);
	return bHybrid;
}
