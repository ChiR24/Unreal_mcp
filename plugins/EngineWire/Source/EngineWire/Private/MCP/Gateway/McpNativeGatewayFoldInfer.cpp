#include "MCP/Gateway/McpNativeGatewayFolding.h"

#include "Dom/JsonObject.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

const FMcpCapabilityRecord* McpRecordFitting(const FString& Parent, const TSharedPtr<FJsonObject>& Sent)
{
	const FMcpCapabilityRecord* Fit = nullptr;
	for (const FMcpCapabilityRecord& Record : FMcpCapabilityStore::Get().GetRecords())
	{
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if ((!Parent.IsEmpty() && Record.Parent != Parent) || !Sent.IsValid() || Sent->Values.Num() == 0 ||
			!Record.InputSchema.IsValid() || !Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties))
		{
			continue;
		}
		bool bDeclaresAll = true;
		for (const auto& Param : Sent->Values)
		{
			bDeclaresAll &= (*Properties)->HasField(FString(*Param.Key));
		}
		if (bDeclaresAll)
		{
			if (Fit)
			{
				return nullptr; // several fit: the action list, or search, decides
			}
			Fit = &Record;
		}
	}
	return Fit;
}

FString McpToolActionFitting(const FString& Tool, const TSharedPtr<FJsonObject>& Sent)
{
	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	const FString Parent = Index.ResolveToolNamespace(Tool);
	const FMcpCapabilityRecord* Fit = Parent.IsEmpty() ? nullptr : McpRecordFitting(Parent, Sent);
	return Fit ? Index.GetLegacyActionForCapability(Fit->Id) : FString();
}

TArray<FString> McpFoldSelectorCandidates(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	TOptional<TArray<FString>> Candidates;
	if (!Params.IsValid())
	{
		return {};
	}
	for (const auto& Param : Params->Values)
	{
		if (const TArray<FString>* Owners = Record.DispatchByDeclaredBy.Find(FString(*Param.Key)))
		{
			if (!Candidates.IsSet())
			{
				Candidates = *Owners;
			}
			Candidates->RemoveAll([Owners](const FString& Value) { return !Owners->Contains(Value); });
		}
	}
	return Candidates.Get(TArray<FString>());
}

// widgetName for widget, property for propertyName, one className for the list classNames, and path for the savePath of what makes
// an asset: a neighbour of a declared name that can mean nothing else. 32 of 415 calls refused for a parameter's name had sent
// one. A name that merely holds the other is none: excludeFilter is no filter. Nor is action one: it says what runs, and no
// parameter sets that.
FString McpDeclaredName(const FMcpCapabilityRecord& Record, const FString& Name)
{
	const TSharedPtr<FJsonObject> Declared = McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
	if (!Declared.IsValid() || Declared->HasField(Name))
	{
		return Name;
	}
	TArray<FString> Near = {Name + TEXT("Name"), Name + TEXT("s")};
	Near.Add(Name.EndsWith(TEXT("Name"), ESearchCase::CaseSensitive) ? Name.LeftChop(4) : Name == TEXT("path") ? TEXT("savePath") : Name == TEXT("savePath") ? TEXT("path") : TEXT(""));
	Near.RemoveAll([&Declared](const FString& Each) { return !Declared->HasField(Each) || Each == TEXT("action"); });
	const TSharedPtr<FJsonObject> Schema = Near.Num() == 1 ? McpHandlerUtils::GetObjectFieldOrNull(Declared, Near[0]) : nullptr;
	const TSharedPtr<FJsonObject> Items = McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("items")); // of a list
	FString Type;
	return Schema.IsValid() && (Items.IsValid() ? Items : Schema)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("string") ? Near[0] : Name;
}

static void TakeNeighbourNames(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	TMap<FString, FString> Meant;
	if (Params.IsValid())
	{
		for (const auto& Param : Params->Values)
		{
			const FString Name(*Param.Key), Declared = McpDeclaredName(Record, Name);
			if (Declared != Name && !Params->HasField(Declared) && Param.Value.IsValid() && Param.Value->Type == EJson::String)
			{
				Meant.Add(Name, Declared);
			}
		}
	}
	for (const TPair<FString, FString>& Each : Meant)
	{
		const TSharedPtr<FJsonValue> Value = Params->TryGetField(Each.Key);
		const TSharedPtr<FJsonObject> Properties = McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
		const bool bList = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(Properties, Each.Value), TEXT("items")).IsValid();
		Params->RemoveField(Each.Key);
		Params->SetField(Each.Value, bList ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{Value})) : Value);
	}
}

// A call that omits the selector runs the variant its parameters point to:
// every sent parameter the variants do not all share must be declared by one
// and the same variant.
void McpInferParams(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	TakeNeighbourNames(Record, Params);
	if (Record.DispatchBySelector.IsEmpty() || !Params.IsValid() || Params->HasField(Record.DispatchBySelector))
	{
		return;
	}
	// One of its choices, or the old name of one, under a name the contract has not got: inspect "find_functions" for info
	// "functions". Two of them say nothing.
	const TSharedPtr<FJsonObject>* Declared = nullptr;
	TArray<TPair<FString, FString>> Misnamed;
	for (const auto& Param : Params->Values)
	{
		const FString Name(*Param.Key);
		FString Word;
		if (Record.InputSchema.IsValid() && Record.InputSchema->TryGetObjectField(TEXT("properties"), Declared) && !(*Declared)->HasField(Name) &&
			Param.Value.IsValid() && Param.Value->Type == EJson::String && Param.Value->TryGetString(Word))
		{
			const FString* const OfAction = Record.DispatchByActions.FindKey(Word);
			if (OfAction || Record.DispatchByActions.Contains(Word))
			{
				Misnamed.Emplace(Name, OfAction ? *OfAction : Word);
			}
		}
	}
	if (Misnamed.Num() == 1)
	{
		Params->RemoveField(Misnamed[0].Key);
		Params->SetStringField(Record.DispatchBySelector, Misnamed[0].Value);
		return;
	}
	const TArray<FString> Candidates = McpFoldSelectorCandidates(Record, Params);
	if (Candidates.Num() == 1)
	{
		Params->SetStringField(Record.DispatchBySelector, Candidates[0]);
		return;
	}
	// A family whose primary is none of its members runs the variant its selector's schema default names when the call
	// leaves the selector out (get_editor_state: world_settings); a primary that is a member dispatches itself.
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const TSharedPtr<FJsonObject>* Selector = nullptr;
	FString Default;
	if (!Record.DispatchByActions.FindKey(Record.DispatchAction) && Record.InputSchema.IsValid() &&
		Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties) &&
		(*Properties)->TryGetObjectField(Record.DispatchBySelector, Selector) &&
		(*Selector)->TryGetStringField(TEXT("default"), Default) && Record.DispatchByActions.Contains(Default))
	{
		Params->SetStringField(Record.DispatchBySelector, Default);
	}
}
