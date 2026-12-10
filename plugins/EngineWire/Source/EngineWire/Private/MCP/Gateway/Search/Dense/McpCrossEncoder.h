#pragma once

#include "CoreMinimal.h"

struct FMcpCapabilityRecord;
struct FMcpRerankCandidate;

// The last stage of search's ranking: a cross-encoder reads the request and a record's text together, as one sequence,
// and scores how well the record answers it (BERT re-ranking: Nogueira and Cho, "Passage Re-ranking with BERT", 2019).
// Unlike the dense half, whose two vectors are made apart, every word of the request attends to every word of the
// record, so it tells apart capabilities whose texts share the request's words but not its sense. It reads only the
// few records the hybrid ranking puts first (retrieve, then re-rank), and its score is fused with theirs.
// The model is ms-marco-MiniLM-L-6-v2 (Wang et al., "MiniLM", NeurIPS 2020; trained on MS MARCO passage ranking;
// Apache 2.0), tuned on requests written for each capability against its nearest wrong ones, then against the records
// the hybrid ranking puts beside it (Resources/Search/ms-marco-MiniLM-L-6-v2, int8 as the dense encoder's).
namespace McpCrossEncoder
{
/** Records the hybrid ranking puts first that the cross-encoder rescores. */
constexpr int32 Rescored = 10;
/** Words a request holds before the cross-encoder rescores it: a request of one or two words names what it wants,
 *  and the hybrid ranking finds it better alone (chosen on the development sets, with the weight and share below, by
 *  the most requests ranked first over them; the hybrid weights scored out of fold where they were fitted). */
constexpr int32 MinRequestWords = 3;
/** The cross-encoder's z-score is added at this weight to the hybrid ranking's z-score over the rescored records. */
constexpr double FusionWeight = 1.0;
/** The hybrid ranking's softmax share for its first record over the rescored ones at which the cross-encoder is not
 *  run: chosen with the weight and word count above, where it leaves the hybrid pick alone for two in three to five
 *  in six requests of three words or more, ones it ranks right 94 to 99 times in 100 on the hand-labelled sets. */
constexpr double SkipConfidence = 0.8;
/** Tokens a pair is cut to, [CLS] and both [SEP]s counted, the longer side first (as it was trained). */
constexpr int32 MaxPairTokens = 256;

/** Relevance of Request to each of Docs (one logit each, higher nearer), when the model loads: false otherwise. */
bool Score(const FString& Request, const TArray<FString>& Docs, TArray<float>& OutScores);

/** The pair as the model reads it: [CLS] request [SEP] doc [SEP] and each token's segment (0, then 1). For the tests. */
bool PairIds(const FString& Request, const FString& Doc, TArray<int32>& OutIds, TArray<int32>& OutSegments);

/** Fuses the cross-encoder's scores into Raw (each candidate's hybrid score, Candidates' order) for a request of
 *  MinRequestWords or more whose first record holds under SkipConfidence: the Rescored best by Raw are ordered by
 *  z(Raw) + FusionWeight z(cross-encoder), their values spread back over the span of Raw they held, so they stay above
 *  every record not rescored. */
void Fuse(const FString& Request, const TArray<FMcpCapabilityRecord>& Records, const TArray<FMcpRerankCandidate>& Candidates, TArray<double>& Raw);

/** Why the cross-encoder is off, when it is (no model file, a file that does not load); empty when it loaded. */
FString OffReason();
} // namespace McpCrossEncoder
