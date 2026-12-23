// Field-weighted BM25 over the capability catalog (see the header).

#include "MCP/Gateway/Search/McpSearchBm25.h"

#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchCamelCase.h"
#include "MCP/Gateway/Search/McpSearchPerCatalog.h"
#include "Dom/JsonObject.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogMcpSearchBm25, Log, All);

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

bool FMcpSearchBm25Statistics::Parse(const FString& Json)
{
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	const TArray<TSharedPtr<FJsonValue>>* Lengths = nullptr;
	const TSharedPtr<FJsonObject>* Words = nullptr;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || !Root->TryGetNumberField(TEXT("records"), Records) || Records < 1 ||
		!Root->TryGetArrayField(TEXT("fieldLengths"), Lengths) || Lengths->Num() != McpSearchFieldCount ||
		!Root->TryGetObjectField(TEXT("documents"), Words))
	{
		return false;
	}
	for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
	{
		const TSharedPtr<FJsonValue>& Length = (*Lengths)[Field];
		if (!Length.IsValid() || !Length->TryGetNumber(LengthSums[Field]) || LengthSums[Field] < 0.0) return false;
	}
	for (const auto& Entry : (*Words)->Values)  // the key type differs between engine versions
	{
		int32 Count = 0;
		if (!Entry.Value.IsValid() || !Entry.Value->TryGetNumber(Count) || Count < 1 || Count > Records) return false;
		Documents.Add(FString(*Entry.Key), Count);
	}
	return true;
}

const FMcpSearchBm25Statistics* FMcpSearchBm25Statistics::Frozen()
{
	static const TUniquePtr<FMcpSearchBm25Statistics> Loaded = []() -> TUniquePtr<FMcpSearchBm25Statistics>
	{
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
		const FString Path = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Search"), TEXT("bm25-statistics.json")) : FString();
		FString Json;
		TUniquePtr<FMcpSearchBm25Statistics> Statistics = MakeUnique<FMcpSearchBm25Statistics>();
		if (Path.IsEmpty() || !FFileHelper::LoadFileToString(Json, *Path) || !Statistics->Parse(Json))
		{
			UE_LOG(LogMcpSearchBm25, Warning, TEXT("Search statistics did not load from '%s'; search counts the catalog's own records."), *Path);
			return nullptr;
		}
		UE_LOG(LogMcpSearchBm25, Log, TEXT("Search statistics: %d records, %d words."), Statistics->Records, Statistics->Documents.Num());
		return Statistics;
	}();
	return Loaded.Get();
}

FMcpSearchBm25Index::FMcpSearchBm25Index(const TArray<FMcpCapabilityRecord>& StoreRecords, const FMcpSearchBm25Statistics* Statistics)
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
	const double Total = Statistics ? Statistics->Records : Records.Num();
	for (const TPair<FString, int32>& Entry : Documents)
	{
		const int32* Frozen = Statistics ? Statistics->Documents.Find(Entry.Key) : nullptr;
		const double Holding = FMath::Min<double>(Frozen ? *Frozen : Entry.Value, Total);
		Idfs.Add(Entry.Key, FMath::Loge(1.0 + (Total - Holding + 0.5) / (Holding + 0.5)));
		RarestIdf = FMath::Max(RarestIdf, Idfs[Entry.Key]);
	}
	for (int32 Field = 0; Field < McpSearchFieldCount; ++Field)
	{
		double Sum = 0.0;
		for (const FMcpSearchBm25Record& Record : Records) Sum += Record.Lengths[Field];
		AverageLengths[Field] = (Statistics ? Statistics->LengthSums[Field] : Sum) / FMath::Max(1.0, Total);
	}
}

const FMcpSearchBm25Index& FMcpSearchBm25Index::Get(const FMcpCapabilityStore& Store)
{
	// Built once for each catalog (McpSearchPerCatalog.h), whose records this index follows one for one.
	static TMcpPerCatalog<FMcpSearchBm25Index> Indexes;
	return Indexes.Get(Store, [&Store]()
	{
		return TUniquePtr<FMcpSearchBm25Index>(new FMcpSearchBm25Index(Store.GetRecords(), FMcpSearchBm25Statistics::Frozen()));
	});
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
