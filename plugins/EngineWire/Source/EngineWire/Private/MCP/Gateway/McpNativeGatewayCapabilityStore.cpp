#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
// McpNativeGatewayCapabilityStore.cpp — see header for the fail-closed contract.

#include "MCP/Extensions/McpExtensions.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Gateway/Search/McpSearchIntentFamilies.h"
#include "MCP/Gateway/Search/McpSearchPlanners.h"
#include "MCP/Generated/McpGeneratedCapabilityShards.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString ConcatenateShard(const McpGeneratedCapabilityShards::FMcpCapabilityShard& Shard)
{
	FString Payload;
	for (int32 Index = 0; Index < Shard.ChunkCount; ++Index)
	{
		Payload.Append(Shard.Chunks[Index]);
	}
	return Payload;
}

TArray<FString> ReadStringArray(const TSharedPtr<FJsonObject>& Owner, const TCHAR* Field)
{
	TArray<FString> Values;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Owner.IsValid() && Owner->TryGetArrayField(Field, Items) && Items)
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			FString Value;
			if (Item.IsValid() && McpHandlerUtils::TryGetJsonValueString(Item, Value)) Values.Add(Value);
		}
	}
	return Values;
}

bool ParseRecord(const TSharedPtr<FJsonObject>& Entry, FMcpCapabilityRecord& Out, FString& OutError)
{
	const TSharedPtr<FJsonObject> Record = McpHandlerUtils::GetObjectFieldOrNull(Entry, TEXT("record"));
	if (!Record.IsValid())
	{
		OutError = TEXT("entry is missing its 'record' object");
		return false;
	}
	const TSharedPtr<FJsonObject> Discovery = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("discovery"));
	const TSharedPtr<FJsonObject> Routing = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("routing"));
	const TSharedPtr<FJsonObject> Schemas = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("schemas"));
	const TSharedPtr<FJsonObject> Hashes = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("hashes"));
	if (!Record->TryGetStringField(TEXT("id"), Out.Id) || Out.Id.IsEmpty())
	{
		OutError = TEXT("record is missing a non-empty 'id'");
		return false;
	}
	if (!Discovery.IsValid() || !Routing.IsValid() || !Schemas.IsValid() || !Hashes.IsValid())
	{
		OutError = FString::Printf(
			TEXT("record '%s' is missing discovery/routing/schemas/hashes"), *Out.Id);
		return false;
	}
	if (!Routing->TryGetStringField(TEXT("parentTool"), Out.Parent) ||
		!Routing->TryGetStringField(TEXT("dispatchAction"), Out.DispatchAction) ||
		Out.Parent.IsEmpty() || Out.DispatchAction.IsEmpty())
	{
		OutError = FString::Printf(TEXT("record '%s' has incomplete routing"), *Out.Id);
		return false;
	}
	if (!McpParseRecordFolding(Record, Out, OutError))
	{
		return false;
	}
	Out.InputSchema = McpHandlerUtils::GetObjectFieldOrNull(Schemas, TEXT("input"));
	Out.OutputSchema = McpHandlerUtils::GetObjectFieldOrNull(Schemas, TEXT("output"));
	if (!Out.InputSchema.IsValid() || !Out.OutputSchema.IsValid())
	{
		OutError = FString::Printf(TEXT("record '%s' is missing an exact input/output schema"), *Out.Id);
		return false;
	}

	Discovery->TryGetStringField(TEXT("domain"), Out.Domain);
	Discovery->TryGetStringField(TEXT("family"), Out.Family);
	const bool bNamesIntent = Discovery->TryGetStringField(TEXT("intent"), Out.Intent);
	if (bNamesIntent && !McpFindIntentFamily(Out.Intent))
	{
		OutError = FString::Printf(TEXT("record '%s' names '%s', which is none of the 12 intent families"), *Out.Id, *Out.Intent);
		return false;
	}
	Discovery->TryGetStringField(TEXT("summary"), Out.Summary);
	Out.Topics = ReadStringArray(Discovery, TEXT("topics"));
	Out.Aliases = ReadStringArray(Record, TEXT("aliases"));
	Out.WhenToUse = ReadStringArray(Discovery, TEXT("whenToUse"));
	Out.WhenNotToUse = ReadStringArray(Discovery, TEXT("whenNotToUse"));
	Out.Composes = ReadStringArray(Discovery, TEXT("composes"));

	Out.Availability = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("availability"));
	Out.Behavior = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("behavior"));
	Out.Policy = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("policy"));
	Out.Cost = McpHandlerUtils::GetObjectFieldOrNull(Record, TEXT("cost"));
	Out.Hashes = Hashes;
	if (Out.Behavior.IsValid()) Out.Behavior->TryGetStringField(TEXT("effect"), Out.Effect);
	// Every generated record names its family. An extension provider's record written before discovery.intent existed
	// is placed by its effect: a read inspects the world, anything else changes it as a patch does.
	if (!bNamesIntent) Out.Intent = Out.Effect == TEXT("read") ? TEXT("world.query") : TEXT("patch.apply");

	const TArray<TSharedPtr<FJsonValue>>* Examples = nullptr;
	if (Record->TryGetArrayField(TEXT("examples"), Examples) && Examples)
	{
		Out.Examples = *Examples;
	}
	return true;
}

TArray<FString> DistinctSorted(const TArray<FMcpCapabilityRecord>& Records,
	TFunctionRef<FString(const FMcpCapabilityRecord&)> Project)
{
	TArray<const FMcpCapabilityRecord*> Pointers;
	for (const FMcpCapabilityRecord& Record : Records)
	{
		Pointers.Add(&Record);
	}
	return McpDistinctSorted(Pointers, Project);
}
}

bool McpParseCapabilityRecord(const TSharedPtr<FJsonObject>& Entry, FMcpCapabilityRecord& Out, FString& OutError)
{
	return ParseRecord(Entry, Out, OutError);
}

const TCHAR* McpCapabilityStoreStatusToken(EMcpCapabilityStoreStatus Status)
{
	switch (Status)
	{
	case EMcpCapabilityStoreStatus::Ready: return TEXT("READY");
	case EMcpCapabilityStoreStatus::ShardParseFailed: return TEXT("SHARD_PARSE_FAILED");
	case EMcpCapabilityStoreStatus::ShardRecordInvalid: return TEXT("SHARD_RECORD_INVALID");
	case EMcpCapabilityStoreStatus::RecordCountMismatch: return TEXT("RECORD_COUNT_MISMATCH");
	}
	return TEXT("SHARD_PARSE_FAILED");
}

FMcpCapabilityStore FMcpCapabilityStore::FromShards()
{
	FMcpCapabilityStore Store;
	TArray<FMcpCapabilityRecord> Loaded;

	for (int32 ShardIndex = 0; ShardIndex < McpGeneratedCapabilityShards::Num(); ++ShardIndex)
	{
		const McpGeneratedCapabilityShards::FMcpCapabilityShard& Shard =
			McpGeneratedCapabilityShards::At(ShardIndex);
		const FString Payload = ConcatenateShard(Shard);

		TArray<TSharedPtr<FJsonValue>> Entries;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Payload);
		if (!FJsonSerializer::Deserialize(Reader, Entries))
		{
			Store.Status = EMcpCapabilityStoreStatus::ShardParseFailed;
			Store.StatusDetail = FString::Printf(
				TEXT("shard '%s' is not parsable JSON"), Shard.ParentTool);
			return Store;
		}
		if (Entries.Num() != Shard.RecordCount)
		{
			Store.Status = EMcpCapabilityStoreStatus::RecordCountMismatch;
			Store.StatusDetail = FString::Printf(
				TEXT("shard '%s' declares %d records but carries %d"),
				Shard.ParentTool, Shard.RecordCount, Entries.Num());
			return Store;
		}
		for (const TSharedPtr<FJsonValue>& Entry : Entries)
		{
			FMcpCapabilityRecord Record;
			FString Error;
			if (!Entry.IsValid() || Entry->Type != EJson::Object ||
				!ParseRecord(Entry->AsObject(), Record, Error))
			{
				Store.Status = EMcpCapabilityStoreStatus::ShardRecordInvalid;
				Store.StatusDetail = FString::Printf(
					TEXT("shard '%s': %s"), Shard.ParentTool, *Error);
				return Store;
			}
			Loaded.Add(MoveTemp(Record));
		}
	}

	if (Loaded.Num() != McpGeneratedCapabilityShards::TotalRecordCount())
	{
		Store.Status = EMcpCapabilityStoreStatus::RecordCountMismatch;
		Store.StatusDetail = FString::Printf(
			TEXT("loaded %d records but the generated index declares %d"),
			Loaded.Num(), McpGeneratedCapabilityShards::TotalRecordCount());
		return Store;
	}

	// Trusted extension providers join here, after the generated records are counted (McpExtensions.h).
	TSet<FString> BuiltinIds;
	for (const FMcpCapabilityRecord& Record : Loaded) BuiltinIds.Add(Record.Id);
	const McpExtensions::FCollected& Extensions = McpExtensions::Get(BuiltinIds);
	Loaded.Append(Extensions.Records);
	Store.ExtensionCount = Extensions.Records.Num();
	Loaded.Sort([](const FMcpCapabilityRecord& L, const FMcpCapabilityRecord& R)
		{ return L.Id.Compare(R.Id, ESearchCase::CaseSensitive) < 0; });
	McpSearchPlanners::Link(Loaded);
	Store.Records = MoveTemp(Loaded);
	Store.CatalogRevision = McpGeneratedCapabilityShards::CatalogRevision();
	Store.Status = EMcpCapabilityStoreStatus::Ready;
	return Store;
}

const FMcpCapabilityStore& FMcpCapabilityStore::Get()
{
	static const FMcpCapabilityStore Store = FMcpCapabilityStore::FromShards();
	return Store;
}

TArray<FString> FMcpCapabilityStore::GetParents() const
{
	return DistinctSorted(Records, [](const FMcpCapabilityRecord& R) -> FString { return R.Parent; });
}

TArray<FString> FMcpCapabilityStore::GetDomains() const
{
	return DistinctSorted(Records, [](const FMcpCapabilityRecord& R) -> FString { return R.Domain; });
}

TArray<const FMcpCapabilityRecord*> FMcpCapabilityStore::GetRecordsForParent(const FString& Parent) const
{
	TArray<const FMcpCapabilityRecord*> Matches;
	for (const FMcpCapabilityRecord& Record : Records)
	{
		if (Record.Parent.Equals(Parent, ESearchCase::CaseSensitive)) Matches.Add(&Record);
	}
	return Matches;
}

const FMcpCapabilityRecord* FMcpCapabilityStore::FindByParentAction(
	const FString& Parent, const FString& Action) const
{
	// Resolve the PUBLIC action name (the capability id's leaf) first — that is
	// the name execute accepts and the name search advertises. Matching only
	// DispatchAction made describe and execute disagree in BOTH directions:
	//   * manage_audio — all 50 capabilities share DispatchAction "manage_audio",
	//     so describe{action:"create_metasound"} was UNKNOWN_ACTION even though
	//     execute ran it, and describe{action:"manage_audio"} answered with one
	//     arbitrary sibling's contract (add_cue_node) for all 50.
	//   * build_environment — describe{action:"add_foliage_type"} resolved via
	//     DispatchAction while execute refused it, the error telling the caller
	//     to "call describe before execute", which is what they had just done.
	// DispatchAction is kept as a fallback so internal-routing spellings that
	// already worked keep working.
	for (const FMcpCapabilityRecord& Record : Records)
	{
		if (Record.Parent.Equals(Parent, ESearchCase::CaseSensitive) &&
			McpCapabilityPublicAction(Record).Equals(Action, ESearchCase::CaseSensitive)) return &Record;
	}
	for (const FMcpCapabilityRecord& Record : Records)
	{
		if (Record.Parent.Equals(Parent, ESearchCase::CaseSensitive) &&
			Record.DispatchAction.Equals(Action, ESearchCase::CaseSensitive)) return &Record;
	}
	// A folded family keeps every former name as a legacy pair, so describe by
	// an old name resolves to the record that folded it, as execute does.
	for (const FMcpCapabilityRecord& Record : Records)
	{
		if (Record.Parent.Equals(Parent, ESearchCase::CaseSensitive) &&
			McpFindLegacyPair(Record, Action) != nullptr) return &Record;
	}
	return nullptr;
}

TArray<FString> FMcpCapabilityStore::GetParentsWithAction(const FString& Action) const
{
	TArray<FString> Owners;
	for (const FString& Parent : GetParents())
	{
		if (FindByParentAction(Parent, Action)) Owners.Add(Parent);
	}
	return Owners;
}
