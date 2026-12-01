// Field-weighted BM25 over the capability catalog (see the header).

#include "MCP/Gateway/Search/McpSearchBm25.h"

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/McpSearchPerCatalog.h"

void McpSearchBm25Terms(const FString& Text, TArray<FString>& OutTerms)
{
	TArray<FString> Words;
	McpSearchWords(McpSplitCamelCase(Text), Words);
	for (FString& Word : Words)
	{
		if (!McpSearchIsFunctionWord(Word)) OutTerms.Add(MoveTemp(Word));
	}
}

namespace
{
void AddField(FMcpSearchBm25Record& Out, EMcpSearchField Field, const TArray<FString>& Texts)
{
	TArray<FString> Terms;
	for (const FString& Text : Texts) McpSearchBm25Terms(Text, Terms);
	const int32 At = static_cast<int32>(Field);
	for (const FString& Term : Terms)
	{
		++Out.Counts[At].FindOrAdd(Term);
		Out.Words.Add(Term);
	}
	Out.Lengths[At] = Terms.Num();
}
}

FMcpSearchBm25Index::FMcpSearchBm25Index(const TArray<FMcpCapabilityRecord>& StoreRecords)
{
	Records.Reserve(StoreRecords.Num());
	TMap<FString, int32> Documents;
	for (const FMcpCapabilityRecord& Record : StoreRecords)
	{
		FMcpSearchBm25Record& Out = Records.AddDefaulted_GetRef();
		TArray<FString> Names = { McpLastDottedSegment(Record.Id) };
		for (const FString& Alias : Record.Aliases) Names.Add(McpLastDottedSegment(Alias));
		AddField(Out, EMcpSearchField::Names, Names);
		AddField(Out, EMcpSearchField::Topics, Record.Topics);
		AddField(Out, EMcpSearchField::Summary, { Record.Summary });
		AddField(Out, EMcpSearchField::WhenToUse, Record.WhenToUse);
		AddField(Out, EMcpSearchField::Context, { Record.Family, Record.Domain, Record.Parent });
		TArray<FString> Own;
		McpSearchBm25Terms(McpLastDottedSegment(Record.Id), Own);
		Out.Own.Append(Own);
		for (const FString& Word : Out.Words) ++Documents.FindOrAdd(Word);
	}
	const double Total = Records.Num();
	for (const TPair<FString, int32>& Entry : Documents)
	{
		Idfs.Add(Entry.Key, FMath::Loge(1.0 + (Total - Entry.Value + 0.5) / (Entry.Value + 0.5)));
	}
	for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
	{
		double Sum = 0.0;
		for (const FMcpSearchBm25Record& Record : Records) Sum += Record.Lengths[Field];
		AverageLengths[Field] = Sum / FMath::Max(1.0, Total);
	}
}

const FMcpSearchBm25Index& FMcpSearchBm25Index::Get(const FMcpCapabilityStore& Store)
{
	// Built once for each catalog (McpSearchPerCatalog.h), whose records this index follows one for one.
	static TMcpPerCatalog<FMcpSearchBm25Index> Indexes;
	return Indexes.Get(Store, [&Store]() { return TUniquePtr<FMcpSearchBm25Index>(new FMcpSearchBm25Index(Store.GetRecords())); });
}

double FMcpSearchBm25Index::Idf(const FString& Word) const
{
	const double* Found = Idfs.Find(Word);
	return Found ? *Found : 0.0;
}

double FMcpSearchBm25Index::Score(const FMcpSearchBm25Record& Record, const TArray<FString>& Words, const double (&Weights)[McpSearchFieldCount]) const
{
	double Score = 0.0;
	for (const FString& Word : Words)
	{
		double Frequency = 0.0;
		for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
		{
			const int32* Count = Weights[Field] != 0.0 ? Record.Counts[Field].Find(Word) : nullptr;
			if (!Count) continue;
			const double Norm = 1.0 - McpBm25B + McpBm25B * Record.Lengths[Field] / FMath::Max(AverageLengths[Field], 1e-9);
			Frequency += Weights[Field] * *Count / Norm;
		}
		if (Frequency > 0.0) Score += Idf(Word) * Frequency * (McpBm25K1 + 1.0) / (Frequency + McpBm25K1);
	}
	return Score;
}
