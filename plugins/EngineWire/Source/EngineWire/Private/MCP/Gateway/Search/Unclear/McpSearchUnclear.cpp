// Whether search's first row clearly answers the request, and what the reply says when it does not (see the header).

#include "MCP/Gateway/Search/Unclear/McpSearchUnclear.h"

#include "Domains/SystemControl/Python/McpPythonCoverage.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/Dense/McpCrossEncoder.h"
#include "MCP/Gateway/Search/Dense/McpDenseSearch.h"
#include "MCP/Gateway/Search/McpSearchBm25.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/McpSearchTypos.h"

namespace McpSearchUnclear
{
namespace
{
// Only a request as an agent writes one is judged: of 1,267 recorded searches none had more than nine words, and 99 in a
// hundred at most seven. In a longer one, a user's own sentence, most words say nothing about the job: the rule below
// would doubt 6 of 22 right answers.
constexpr int32 MostWords = 8;
// A first row is clear when Read + HeldWeight * Held is not negative: Read is the cross-encoder's logit for the request
// beside the record (about -8 for no relation, 10 for a sure answer), Held the share of the request's words the record
// holds. Chosen 2026-12-22 on the probe sets, those searches, requests in everyday words and jobs nothing is made for
// (tests/eval/unclear-probe.data.ts): of 1,019 requests whose first row was right 7 are doubted, none of the agents' own,
// and 95 of the 126 jobs are told so. EngineWire.Gateway.SearchHeldOut holds it to requests it was not chosen on.
constexpr double HeldWeight = 8.0;
// A record that holds nearly every word is clear without the cross-encoder, which then costs nothing: four in five of the
// requests answered right, and none of the jobs.
constexpr double HeldForSure = 0.95;
// Where the cross-encoder is off words alone decide, and find fewer. tests/eval/unclear.test.ts holds the counts.
constexpr double HeldByWords = 0.35;

const TCHAR* const Advice = TEXT("None of these clearly matches the request; they are only the nearest. Take one if its summary does the job. "
	"If none does, search once more with other plain English words for the object and what should happen to it. Still none: read or set any property "
	"(inspect get_property, set_property), call a function (control_actor call_actor_function) or write game logic "
	"(blueprint write_graph_from_code). Python (system_control execute_python) is the last resort.");

// The share of the request's content words the record holds, each weighted by how rare it is (idf). A word no record holds
// counts as the rarest, being the best sign that the job is not here; the ranking gives it nothing.
double HeldShare(const FString& Request, int32 Record, const FMcpCapabilityStore& Store)
{
	TArray<FString> Words;
	TArray<FString> Content;
	McpSearchWords(Request, Words);
	McpSearchContentWords(Words, Content);
	const FMcpSearchBm25Index& Index = FMcpSearchBm25Index::Get(Store);
	double Asked = 0.0;
	double Held = 0.0;
	for (const FString& Word : Content)
	{
		const double Known = Index.Idf(Word);
		const double Weight = Known > 0.0 ? Known : Index.GetRarestIdf();
		Asked += Weight;
		if (Index.GetRecords()[Record].Words.Contains(Word)) Held += Weight;
	}
	return Asked > 0.0 ? Held / Asked : 0.0;
}

bool IsClear(const FString& Query, int32 First, const FMcpCapabilityStore& Store)
{
	// The request as the ranking read it (McpGatewaySearchCapabilities).
	TArray<FMcpQueryCorrection> Corrections;
	const FString Request = McpCorrectQuery(McpSplitCamelCase(Query.Left(512).TrimStartAndEnd()).ToLower(), Store, Corrections);
	const double Held = HeldShare(Request, First, Store);
	if (Held >= HeldForSure) return true;
	TArray<float> Read;
	return McpCrossEncoder::Score(Request, {McpDenseSearch::DocText(Store.GetRecords()[First])}, Read)
		? Read[0] + HeldWeight * Held >= 0.0 : Held >= HeldByWords;
}

// The rows of a finished first page of an unfiltered short query; null for any other result, which is not judged.
const TArray<TSharedPtr<FJsonValue>>* JudgedRows(const TSharedPtr<FJsonObject>& Result, const FMcpDiscoveryQuery& Input)
{
	const bool bFiltered = Input.bHasDomain || Input.bHasFamily || Input.bHasTool || Input.bHasAction || Input.bHasCapability ||
		Input.bHasEffect || Input.bHasIntent;
	TArray<FString> Words;
	Input.Query.ParseIntoArrayWS(Words);
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	bool bOk = false;
	// A page that lists a saved recipe for the request has its answer there, and one no row fits (maxBytes) found some.
	return Result.IsValid() && !Result->HasField(TEXT("recipes")) && !Result->HasField(TEXT("budgetExceeded")) && !bFiltered && !Input.bHasCursor && Input.Offset == 0 &&
		Words.Num() > 0 && Words.Num() <= MostWords && Result->TryGetBoolField(TEXT("success"), bOk) && bOk &&
		Result->TryGetArrayField(TEXT("results"), Rows) ? Rows : nullptr;
}
} // namespace

TSharedPtr<FJsonObject> Judge(const TSharedPtr<FJsonObject>& Result, const FMcpDiscoveryQuery& Input, const FMcpCapabilityStore& Store, bool bKeep)
{
	const TArray<TSharedPtr<FJsonValue>>* Rows = JudgedRows(Result, Input);
	if (!Rows) return Result;
	TArray<FString> Nearest;
	for (const TSharedPtr<FJsonValue>& Row : *Rows)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Id;
		if (Nearest.Num() < 3 && Row.IsValid() && Row->TryGetObject(Object) && (*Object)->TryGetStringField(TEXT("capability"), Id)) Nearest.Add(Id);
	}
	const int32 First = Nearest.Num() == 0 ? INDEX_NONE
		: Store.GetRecords().IndexOfByPredicate([&Nearest](const FMcpCapabilityRecord& Each) { return Each.Id == Nearest[0]; });
	if (First != INDEX_NONE && IsClear(Input.Query, First, Store)) return Result;
	if (bKeep) McpPythonCoverage::RecordSearch(Input.Query, Nearest);
	if (First == INDEX_NONE) return Result; // no row at all: the empty page has advice of its own (McpSearchEmptyAdvice)

	// The note goes first, ahead of the rows it is about, and the first row gives up its ready execute call: that one is for
	// a hit a caller may run without reading more.
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("noClearMatch"), Advice);
	for (const auto& Field : Result->Values) Out->SetField(McpJsonKey(Field.Key), Field.Value);
	TArray<TSharedPtr<FJsonValue>> Kept = *Rows;
	TSharedPtr<FJsonObject> Top = MakeShared<FJsonObject>();
	for (const auto& Field : Kept[0]->AsObject()->Values)
	{
		const FString Key = McpJsonKey(Field.Key);
		if (Key != TEXT("signature") && Key != TEXT("executeCall")) Top->SetField(Key, Field.Value);
	}
	Kept[0] = MakeShared<FJsonValueObject>(Top);
	Out->SetArrayField(TEXT("results"), Kept);
	return Out;
}
} // namespace McpSearchUnclear
