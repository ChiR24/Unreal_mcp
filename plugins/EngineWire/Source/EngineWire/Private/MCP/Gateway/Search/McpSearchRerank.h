#pragma once

#include "CoreMinimal.h"

class FMcpCapabilityStore;
class FMcpSearchBm25Index;
struct FMcpCapabilityRecord;

// The search ranking (McpSearchRerank.cpp): each candidate record's features, combined by learned weights into one
// score. A candidate is a record a match rule fired on (McpSearchScoreRecord) or BM25 scored (McpSearchBm25.h). The
// weights are a listwise softmax model (ListNet: Cao et al., ICML 2007) fitted to labelled search requests, so the
// match rules, BM25 and the request's intent each count as much as they predict the capability asked for, on wording
// the catalog does not use as well as wording it does. When the dense half is ready (McpDenseSearch.h) the encoder's
// cosine joins as two more features, and the records it ranks first join the candidates though no word of the
// request is theirs (hybrid retrieval), under weights fitted with those features; until then the lexical weights rank.
// The hybrid weights come in two sets: a search of a few words that name what it wants ("set walk speed") and a
// request that describes it (McpRerankDescribedWords or more: "my character walks too slowly, make her faster") weigh
// the same features differently, so each kind is ranked by weights that fit it (McpSearchRerank.cpp). A request of
// McpCrossEncoder::MinRequestWords or more then has the hybrid ranking's first ten read again by a cross-encoder beside
// it when that ranking is unsure (McpCrossEncoder.h).
// The lexical half is mirrored by tests/eval/native-rerank.ts.

/** A feature of a candidate, in the order of McpRerankWeights. Shares are of the best candidate's value for the query. */
enum class EMcpRerankFeature : uint8
{
	Bm25Share,           // BM25 over all fields
	Bm25Rank,            // 1 / (1 + rank by BM25)
	RuleRank,            // 1 / (1 + rank by the match rules), 0 when none fired
	NamesShare,          // BM25 over each field alone
	TopicsShare,
	SummaryShare,
	WhenToUseShare,
	ContextShare,
	ReadAskedRead,       // the request opens with a read word and the record reads
	ReadAskedWrite,      // ... and the record writes or deletes
	DeleteAskedDelete,   // the request opens with a delete word and the record deletes
	DeleteUnasked,       // the record deletes and the request does not open with a delete word
	RuleShare,           // the match rules' score
	RuleMargin,          // for the match rules' first record, how far its score leads the second's
	IdfCoverage,         // the share of the request's idf the record's words hold
	OwnCoverage,         // the share of the record's own action words the request holds
	OwnCovered,          // the request holds every word of the record's own action
	DenseCosine,         // the encoder's cosine of the request to the record (McpDenseSearch.h)
	DenseRank,           // 1 / (1 + rank by that cosine)
	Count
};
constexpr int32 McpRerankFeatureCount = static_cast<int32>(EMcpRerankFeature::Count);
constexpr int32 McpRerankLexicalFeatureCount = static_cast<int32>(EMcpRerankFeature::DenseCosine);
/** A record no lexical signal finds still joins the candidates when the encoder ranks it this high. */
constexpr int32 McpRerankDenseCandidates = 10;
/** Words (McpSearchWords) from which a request describes what it wants rather than naming it, and the hybrid ranking
 *  takes the described-request weights (McpSearchRerank.cpp). Chosen on the development sets with the weights: at four,
 *  agent searches of four keywords ("set scene capture resolution") ranked worse under the described-request weights. */
constexpr int32 McpRerankDescribedWords = 5;

/** How far McpSearchRankCandidates ranks a request. */
enum class EMcpSearchRanking : uint8
{
	/** The lexical ranking alone, whose scores McpSearchConfidentRatioPercent is calibrated on. */
	Lexical,
	/** The hybrid ranking once the encoder is warm (the lexical ranking until then), without the cross-encoder's read. */
	Hybrid,
	/** The hybrid ranking with its first ten read again by the cross-encoder when it is unsure (McpCrossEncoder.h). */
	Reread,
};

struct FMcpRerankCandidate
{
	/** Index into the store's records. */
	int32 Record = INDEX_NONE;
	/** The match rules' score, or INDEX_NONE when none fired. */
	int32 RuleScore = INDEX_NONE;
	/** Filled by McpSearchRerank. */
	double Features[McpRerankFeatureCount] = {};
	int32 Score = 0;
};

/**
 * Scores the candidates for the request: Candidates holds every in-scope record with its rule score (INDEX_NONE when
 * no rule fired); those neither the rules nor BM25 score are dropped. LowerQuery is the corrected lower-case request
 * and ContentWords its content words (McpSearchContentWords). Each kept candidate's Score is McpRerankScoreScale times
 * its share of the first one's, exp(its weighted features less the first's), rounded: the first scores the scale, and
 * the ratio of two scores is the ratio of their softmax probabilities. With DenseCosines the hybrid ranking is read
 * again by the cross-encoder unless bReread is false.
 */
void McpSearchRerank(const FMcpSearchBm25Index& Index, const TArray<FMcpCapabilityRecord>& Records, const FString& LowerQuery,
	const TArray<FString>& ContentWords, TArray<FMcpRerankCandidate>& Candidates, const TArray<float>* DenseCosines = nullptr,
	bool bReread = true);

/**
 * Ranks the request: each candidate (an in-scope record of the store) gets the match rules' score
 * (McpSearchScoreRecord) where one fires, then McpSearchRerank orders them. AllWords and ContentWords are the corrected
 * lower-case Query's words (McpSearchWords, McpSearchContentWords). Ranking says how far (EMcpSearchRanking). True when
 * the dense half ranked them too (hybrid), false when the lexical ranking stood alone (the encoder warming or failed, or
 * Ranking Lexical).
 */
bool McpSearchRankCandidates(const FMcpCapabilityStore& Store, const FString& LowerQuery, const TArray<FString>& AllWords,
	const TArray<FString>& ContentWords, TArray<FMcpRerankCandidate>& Candidates,
	EMcpSearchRanking Ranking = EMcpSearchRanking::Reread);
