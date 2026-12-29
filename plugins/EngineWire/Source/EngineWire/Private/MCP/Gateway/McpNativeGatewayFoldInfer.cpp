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
// an asset: a neighbour of a declared name that can mean nothing else. A name that merely holds the other is none: excludeFilter is
// no filter. Nor is action one: it says what runs, and no parameter sets that. Where no such neighbour is, mesh is a meshPath, the
// words to look for go by eight names, a class to keep by two more, and a path by those of what may lie there and the other way round, of which the action, or the variant asked for,
// reads one; a widget is a Blueprint.
// What deletes takes its own names alone.
FString McpDeclaredName(const FMcpCapabilityRecord& Record, const FString& Name, const FString& Variant)
{
	static const TCHAR* const Same[][2] = {{TEXT(" query search searchText text nameContains nameFilter words filter "), TEXT("query searchText nameFilter words filter")},
		{TEXT(" classFilter assetClass "), TEXT("classNames className")}, {TEXT(" assetPath blueprintPath classPath meshPath materialPath texturePath "), TEXT("objectPath")}, {TEXT(" assetPath blueprintPath "), TEXT("widgetPath")},
		{TEXT(" meshPath materialPath texturePath soundPath "), TEXT("assetPath")}, {TEXT(" assetPath "), TEXT("meshPath materialPath texturePath soundPath")}};
	const TSharedPtr<FJsonObject> Declared = McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
	if (!Declared.IsValid() || Declared->HasField(Name))
	{
		return Name;
	}
	const auto Read = [&](const TArray<FString>& Names)
	{
		return Names.FilterByPredicate([&](const FString& Each)
		{
			const TArray<FString>* const Readers = Variant.IsEmpty() ? nullptr : Record.DispatchByDeclaredBy.Find(Each);
			return Declared->HasField(Each) && Each != TEXT("action") && (!Readers || Readers->Contains(Variant));
		});
	};
	TArray<FString> Near = Read({Name + TEXT("Name"), Name + TEXT("s"), Name.EndsWith(TEXT("Name"), ESearchCase::CaseSensitive) ? Name.LeftChop(4) :
		Name == TEXT("path") ? TEXT("savePath") : Name == TEXT("savePath") ? TEXT("path") : TEXT("")});
	if (Near.Num() == 0 && Record.Effect != TEXT("destructive"))
	{
		Near.Add(Name == TEXT("save") ? FString() : Name + TEXT("Path")); // save is a switch elsewhere
		for (const TCHAR* const* Each : Same)
		{
			TArray<FString> Words;
			FString(Each[1]).ParseIntoArrayWS(Words);
			Near.Append(FString(Each[0]).Contains(TEXT(" ") + Name + TEXT(" "), ESearchCase::CaseSensitive) ? Words : TArray<FString>());
		}
		Near = Read(Near);
	}
	const TSharedPtr<FJsonObject> Schema = Near.Num() == 1 ? McpHandlerUtils::GetObjectFieldOrNull(Declared, Near[0]) : nullptr;
	const TSharedPtr<FJsonObject> Items = McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("items")); // of a list
	FString Type;
	return Schema.IsValid() && (Items.IsValid() ? Items : Schema)->TryGetStringField(TEXT("type"), Type) && Type == TEXT("string") ? Near[0] : Name;
}

static void TakeNeighbourNames(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params, const FString& Variant)
{
	TMap<FString, FString> Meant;
	if (Params.IsValid())
	{
		for (const auto& Param : Params->Values)
		{
			const FString Name(*Param.Key), Declared = McpDeclaredName(Record, Name, Variant);
			if (Declared != Name && !Params->HasField(Declared) && Param.Value.IsValid() && Param.Value->Type == EJson::String)
			{
				Meant.Add(Name, Declared);
			}
		}
	}
	for (const TPair<FString, FString>& Each : Meant)
	{
		if (Params->HasField(Each.Value)) continue; // two names for one: the second is refused by its own
		const TSharedPtr<FJsonValue> Value = Params->TryGetField(Each.Key);
		const TSharedPtr<FJsonObject> Properties = McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
		const bool bList = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(Properties, Each.Value), TEXT("items")).IsValid();
		Params->RemoveField(Each.Key);
		Params->SetField(Each.Value, bList ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{Value})) : Value);
	}
}

FString McpTakeStepFields(const FString& Parent, const FString& Action, const TSharedPtr<FJsonObject>& Step, const TSet<FString>& Own)
{
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	const FMcpCapabilityRecord* const Record = Store.IsReady() ? Store.FindByParentAction(Parent, Action) : nullptr;
	const TSharedPtr<FJsonObject> Declared = Record ? McpHandlerUtils::GetObjectFieldOrNull(Record->InputSchema, TEXT("properties")) : nullptr;
	if (!Declared.IsValid() || Declared->Values.Num() == 0 || !Step.IsValid())
	{
		return FString();
	}
	// The record can be a family's (add_function and add_event are one): a field only another member reads is dropped by this one.
	const FString* const Member = Record->DispatchByActions.FindKey(Action);
	TakeNeighbourNames(*Record, Step, Member ? *Member : FString());
	const auto IsRead = [&](const FString& Name)
	{
		const TArray<FString>* const By = Member ? Record->DispatchByDeclaredBy.Find(Name) : nullptr;
		return Declared->HasField(Name) && (!By || By->Contains(*Member));
	};
	TArray<FString> Unread, Reads;
	for (const auto& Field : Step->Values)
	{
		const FString Name(*Field.Key);
		if (!Own.Contains(Name) && !IsRead(Name)) Unread.Add(Name);
	}
	for (const auto& Field : Declared->Values)
	{
		const FString Name(*Field.Key);
		if (!Own.Contains(Name) && IsRead(Name)) Reads.Add(Name);
	}
	Reads.Sort();
	return Unread.Num() == 0 ? FString() : FString::Printf(TEXT("the %s step does not read %s, so it would be dropped. It reads: %s."), *Action,
		*FString::Join(Unread, TEXT(", ")), *FString::Join(Reads, TEXT(", ")));
}

// The choice of a family told by its old action: info "find_functions" is "functions". Empty for a choice, and for a word that is neither.
FString McpChoiceOfAction(const FMcpCapabilityRecord& Record, const FString& Word)
{
	const FString* const Choice = Record.DispatchByActions.Contains(Word) ? nullptr : Record.DispatchByActions.FindKey(Word);
	return Choice ? *Choice : FString();
}

// A near name is the one meant, unless that is sent too; a name that is neither, with a choice of the family's for a value, is its
// selector: query "search" beside a searchText is lookup "search". A script was refused there for a parameter given twice.
FString McpNameTaken(const FMcpCapabilityRecord& Record, const FString& Name, const FString& Word, const TSet<FString>& Given, const FString& Variant)
{
	const TSharedPtr<FJsonObject> Declared = McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties"));
	const FString Near = McpDeclaredName(Record, Name, Variant);
	if (Near == Name ? Declared.IsValid() && Declared->HasField(Name) : !Given.Contains(Near))
	{
		return Near;
	}
	const bool bChoice = Record.DispatchByActions.Contains(Word) || Record.DispatchByActions.FindKey(Word);
	return bChoice && !Given.Contains(Record.DispatchBySelector) ? Record.DispatchBySelector : Name;
}

// A listing asked for more rows than its page holds answers a full page: each says how many more there are. Refused, the same
// question came again with the page's own size, 11 times in four days.
static void TakeFullPage(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	const TSharedPtr<FJsonObject> Limit = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties")), TEXT("limit"));
	double Asked = 0.0, Most = 0.0;
	if (Record.Effect == TEXT("read") && Limit.IsValid() && Limit->TryGetNumberField(TEXT("maximum"), Most) && Params.IsValid() &&
		Params->HasTypedField<EJson::Number>(TEXT("limit")) && Params->TryGetNumberField(TEXT("limit"), Asked) && Asked > Most)
	{
		Params->SetNumberField(TEXT("limit"), Most);
	}
}

// A call that omits the selector runs the variant its parameters point to:
// every sent parameter the variants do not all share must be declared by one
// and the same variant.
void McpInferParams(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Params)
{
	TakeNeighbourNames(Record, Params, Record.DispatchBySelector.IsEmpty() ? FString() : GetJsonStringField(Params, Record.DispatchBySelector));
	TakeFullPage(Record, Params);
	if (Record.DispatchBySelector.IsEmpty() || !Params.IsValid())
	{
		return;
	}
	if (Params->HasField(Record.DispatchBySelector))
	{
		const FString Choice = McpChoiceOfAction(Record, GetJsonStringField(Params, Record.DispatchBySelector));
		if (!Choice.IsEmpty()) Params->SetStringField(Record.DispatchBySelector, Choice);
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
