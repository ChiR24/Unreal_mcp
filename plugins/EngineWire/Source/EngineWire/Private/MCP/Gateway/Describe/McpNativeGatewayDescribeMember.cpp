// Copyright (c) 2025 EngineWire Contributors
// See McpNativeGatewayDescribeMember.h.
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

namespace
{
// "setting=tags|costs: text" kept as "text" when the member is one of those named, dropped when it is not; a line
// that names no member is every member's.
bool MemberLine(const FString& Line, const FString& Selector, const FString& Value, FString& OutText)
{
	FString Head;
	FString Text;
	OutText = Line;
	if (!Line.Split(TEXT(": "), &Head, &Text) || !Head.StartsWith(Selector + TEXT("="), ESearchCase::CaseSensitive))
	{
		return true;
	}
	TArray<FString> Named;
	Head.RightChop(Selector.Len() + 1).ParseIntoArray(Named, TEXT("|"), true);
	OutText = Text;
	return Named.Contains(Value);
}

TArray<TSharedPtr<FJsonValue>> MemberLines(const TSharedPtr<FJsonObject>& Contract, const TCHAR* Field, const FString& Selector, const FString& Value)
{
	TArray<TSharedPtr<FJsonValue>> Kept;
	const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
	if (!Contract->TryGetArrayField(Field, Lines) || !Lines) return Kept;
	for (const TSharedPtr<FJsonValue>& Each : *Lines)
	{
		FString Line;
		FString Text;
		if (Each.IsValid() && Each->TryGetString(Line) && MemberLine(Line, Selector, Value, Text)) Kept.Add(MakeShared<FJsonValueString>(Text));
	}
	return Kept;
}

// The selector's description is one line a member ("duration: Set a ..."): the head line and this member's. A member
// that must name itself is not told the selector may be left out ("...; omit for 'duration'.").
FString MemberOfDescription(const FString& Description, const FString& Value, bool bMustName)
{
	TArray<FString> Lines;
	Description.ParseIntoArrayLines(Lines, false);
	const int32 Omit = bMustName && Lines.Num() > 0 ? Lines[0].Find(TEXT("; omit for '"), ESearchCase::CaseSensitive) : INDEX_NONE;
	if (Omit != INDEX_NONE) Lines[0] = Lines[0].Left(Omit) + TEXT(".");
	TArray<FString> Kept;
	for (int32 At = 0; At < Lines.Num(); ++At)
	{
		if (At == 0 || Lines[At].StartsWith(Value + TEXT(": "), ESearchCase::CaseSensitive)) Kept.Add(Lines[At]);
	}
	return FString::Join(Kept.Num() > 1 ? Kept : Lines, TEXT("\n"));
}
} // namespace

FString McpDescribedMember(const FMcpCapabilityRecord& Record, const FString& Action)
{
	if (Record.DispatchBySelector.IsEmpty() || Action.Equals(McpCapabilityPublicAction(Record), ESearchCase::CaseSensitive)) return FString();
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Value.Equals(Action, ESearchCase::CaseSensitive)) return Member.Key;
	}
	// A former name that runs a member by the value it pins (create_trigger_volume, beside the add_trigger_volume above).
	for (const FMcpLegacyPair& Pair : Record.LegacyPairs)
	{
		FString Value;
		if (Pair.IsFolded() && Pair.Action.Equals(Action, ESearchCase::CaseSensitive) && Pair.FoldedPins->TryGetStringField(Record.DispatchBySelector, Value)) return Value;
	}
	return FString();
}

void McpScopeContractToMember(const TSharedPtr<FJsonObject>& Contract, const FMcpCapabilityRecord& Record, const FString& Value)
{
	const FString& Selector = Record.DispatchBySelector;
	const auto Reads = [&Record, &Value](const FString& Name)
	{
		const TArray<FString>* Variants = Record.DispatchByDeclaredBy.Find(Name);
		return !Variants || Variants->Contains(Value);
	};
	// What this member alone requires (routing.dispatchBy.requires), as the family's selector lists it: names, and
	// "a|b" where at least one of them is.
	TArray<FString> Needs;
	const TSharedPtr<FJsonObject> ByMember = McpVariantRequired(Record);
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	if (ByMember.IsValid() && ByMember->TryGetArrayField(Value, Listed) && Listed)
	{
		for (const TSharedPtr<FJsonValue>& Each : *Listed)
		{
			FString Need;
			if (Each.IsValid() && Each->TryGetString(Need)) Needs.Add(Need);
		}
	}
	TArray<TSharedPtr<FJsonValue>> OnlyThis;
	OnlyThis.Add(MakeShared<FJsonValueString>(Value));
	// The schema's objects are the record's own: a new schema with a new properties map, the kept entries shared.
	const TSharedPtr<FJsonObject> Schema = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("inputSchema"));
	const TSharedPtr<FJsonObject> Properties = Schema.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("properties")) : nullptr;
	// A call that leaves the selector out runs the family's default member: any other member must send it, so its
	// contract neither offers that default nor says the selector may be omitted.
	const TSharedPtr<FJsonObject> Chooser = Properties.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Properties, Selector) : nullptr;
	FString Default;
	const bool bMustName = Chooser.IsValid() && Chooser->TryGetStringField(TEXT("default"), Default) && !Default.Equals(Value, ESearchCase::CaseSensitive);
	// The member's own words for a parameter it shares with others by name (routing.dispatchBy.describedBy): the
	// family's description is its first member's, which says bloom where this member means motion blur.
	const auto OwnWords = [&Record, &Value](const FString& Name, FString& OutText)
	{
		const TSharedPtr<FJsonObject>* ByMember = nullptr;
		return Record.DispatchByDescribedBy.IsValid() && Record.DispatchByDescribedBy->TryGetObjectField(Name, ByMember) && ByMember && (*ByMember)->TryGetStringField(Value, OutText);
	};
	int32 Dropped = 0;
	const TArray<TSharedPtr<FJsonValue>>* Parameters = nullptr;
	if (Contract->TryGetArrayField(TEXT("parameters"), Parameters) && Parameters)
	{
		TArray<TSharedPtr<FJsonValue>> Kept;
		for (const TSharedPtr<FJsonValue>& Each : *Parameters)
		{
			const TSharedPtr<FJsonObject>* View = nullptr;
			FString Name;
			FString Description;
			if (!Each.IsValid() || !Each->TryGetObject(View) || !View || !(*View)->TryGetStringField(TEXT("name"), Name))
			{
				Kept.Add(Each);
				continue;
			}
			if (!Reads(Name))
			{
				++Dropped;
				continue;
			}
			// The views are this contract's own (ParameterView makes them): each says what holds for this member, not
			// which members read or require it.
			(*View)->RemoveField(TEXT("variants"));
			(*View)->RemoveField(TEXT("describedBy"));
			if (OwnWords(Name, Description)) (*View)->SetStringField(TEXT("description"), Description);
			(*View)->RemoveField(TEXT("requiredFor"));
			(*View)->RemoveField(TEXT("variantRequired"));
			if (Needs.Contains(Name) || (bMustName && Name == Selector)) (*View)->SetBoolField(TEXT("required"), true);
			if (Name == Selector)
			{
				if ((*View)->HasField(TEXT("enum"))) (*View)->SetArrayField(TEXT("enum"), OnlyThis);
				if ((*View)->TryGetStringField(TEXT("description"), Description)) (*View)->SetStringField(TEXT("description"), MemberOfDescription(Description, Value, bMustName));
			}
			Kept.Add(Each);
		}
		Contract->SetArrayField(TEXT("parameters"), Kept);
	}
	if (Properties.IsValid())
	{
		TSharedPtr<FJsonObject> KeptProperties = MakeShared<FJsonObject>();
		for (const auto& Property : Properties->Values)
		{
			const FString Name = McpJsonKey(Property.Key);
			const TSharedPtr<FJsonObject>* Body = nullptr;
			FString Description;
			if (!Reads(Name)) continue;
			const bool bOwnWords = OwnWords(Name, Description);
			if ((Name == Selector || bOwnWords) && Property.Value.IsValid() && Property.Value->TryGetObject(Body) && Body)
			{
				TSharedPtr<FJsonObject> Own = MakeShared<FJsonObject>();
				Own->Values = (*Body)->Values;
				if (bOwnWords) Own->SetStringField(TEXT("description"), Description);
				if (Name == Selector && Own->HasField(TEXT("enum"))) Own->SetArrayField(TEXT("enum"), OnlyThis);
				if (Name == Selector && Own->TryGetStringField(TEXT("description"), Description)) Own->SetStringField(TEXT("description"), MemberOfDescription(Description, Value, bMustName));
				if (Name == Selector && bMustName) Own->RemoveField(TEXT("default"));
				KeptProperties->SetObjectField(Name, Own);
				continue;
			}
			KeptProperties->SetField(Name, Property.Value);
		}
		TSharedPtr<FJsonObject> KeptSchema = MakeShared<FJsonObject>();
		KeptSchema->Values = Schema->Values;
		KeptSchema->SetObjectField(TEXT("properties"), KeptProperties);
		// What the member requires by name joins what every member does; "a|b" is its own one-of, and without one
		// the family's one-of holds for it less the names it does not read.
		TArray<TSharedPtr<FJsonValue>> Required;
		TArray<FString> OneOf;
		const TArray<TSharedPtr<FJsonValue>>* Had = nullptr;
		if (Schema->TryGetArrayField(TEXT("required"), Had) && Had) Required = *Had;
		TArray<FString> MustSend = Needs;
		if (bMustName) MustSend.Add(Selector);
		for (const FString& Need : MustSend)
		{
			const bool bHave = Required.ContainsByPredicate([&Need](const TSharedPtr<FJsonValue>& Have) { FString Held; return Have.IsValid() && Have->TryGetString(Held) && Held == Need; });
			if (Need.Contains(TEXT("|"))) Need.ParseIntoArray(OneOf, TEXT("|"), true);
			else if (!bHave) Required.Add(MakeShared<FJsonValueString>(Need));
		}
		if (Required.Num() > 0) KeptSchema->SetArrayField(TEXT("required"), Required);
		const TArray<TSharedPtr<FJsonValue>>* Either = nullptr;
		if (OneOf.Num() == 0 && Schema->TryGetArrayField(TEXT("requiredOneOf"), Either) && Either)
		{
			for (const TSharedPtr<FJsonValue>& Each : *Either)
			{
				FString Name;
				if (Each.IsValid() && Each->TryGetString(Name) && Reads(Name)) OneOf.Add(Name);
			}
		}
		if (OneOf.Num() > 0) KeptSchema->SetArrayField(TEXT("requiredOneOf"), McpHandlerUtils::ToJsonStringArray(OneOf));
		else KeptSchema->RemoveField(TEXT("requiredOneOf"));
		Contract->SetObjectField(TEXT("inputSchema"), KeptSchema);
	}
	// Its own examples, each as the call this contract's nextCall sends (McpMemberExamples).
	const TArray<TSharedPtr<FJsonValue>>* Examples = nullptr;
	Contract->TryGetArrayField(TEXT("examples"), Examples);
	const TArray<TSharedPtr<FJsonValue>> OwnExamples = McpMemberExamples(Examples, Record, Value);
	if (OwnExamples.Num() > 0) Contract->SetArrayField(TEXT("examples"), OwnExamples);
	else Contract->RemoveField(TEXT("examples"));
	// What it answers with: the outputs every member declares and its own (routing.dispatchBy.outputsBy), in a schema
	// of this contract's own.
	const TSharedPtr<FJsonObject> Output = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("outputSchema"));
	const TSharedPtr<FJsonObject> Answers = Output.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Output, TEXT("properties")) : nullptr;
	if (Answers.IsValid() && Record.DispatchByOutputsBy.Num() > 0)
	{
		const auto Answered = [&Record, &Value](const FString& Name)
		{
			const TArray<FString>* Variants = Record.DispatchByOutputsBy.Find(Name);
			return !Variants || Variants->Contains(Value);
		};
		TSharedPtr<FJsonObject> KeptAnswers = MakeShared<FJsonObject>();
		for (const auto& Answer : Answers->Values)
		{
			if (Answered(McpJsonKey(Answer.Key))) KeptAnswers->SetField(McpJsonKey(Answer.Key), Answer.Value);
		}
		TArray<TSharedPtr<FJsonValue>> StillRequired;
		const TArray<TSharedPtr<FJsonValue>>* WasRequired = nullptr;
		if (Output->TryGetArrayField(TEXT("required"), WasRequired) && WasRequired)
		{
			for (const TSharedPtr<FJsonValue>& Each : *WasRequired)
			{
				FString Name;
				if (Each.IsValid() && Each->TryGetString(Name) && Answered(Name)) StillRequired.Add(Each);
			}
		}
		TSharedPtr<FJsonObject> KeptOutput = MakeShared<FJsonObject>();
		KeptOutput->Values = Output->Values;
		KeptOutput->SetObjectField(TEXT("properties"), KeptAnswers);
		KeptOutput->SetArrayField(TEXT("required"), StillRequired);
		// The list is what the member's record and examples show. A reply is laid out by the family's outputs, so a field
		// its handler sets under a sibling's output name arrives as well: a shortened list is not a closed one.
		if (KeptAnswers->Values.Num() < Answers->Values.Num()) KeptOutput->RemoveField(TEXT("additionalProperties"));
		Contract->SetObjectField(TEXT("outputSchema"), KeptOutput);
	}
	// Every member's old name is the family's to list.
	Contract->RemoveField(TEXT("legacyIds"));
	Contract->RemoveField(TEXT("aliases"));
	Contract->SetArrayField(TEXT("whenToUse"), MemberLines(Contract, TEXT("whenToUse"), Selector, Value));
	Contract->SetArrayField(TEXT("whenNotToUse"), MemberLines(Contract, TEXT("whenNotToUse"), Selector, Value));
	// The execute call with the member pinned: the caller fills in the rest. A tool that is switched off answers with
	// the call that turns it on, which takes no selector.
	const TSharedPtr<FJsonObject> Next = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("nextCall"));
	const TSharedPtr<FJsonObject>* Params = nullptr;
	FString Operation;
	if (Next.IsValid() && Next->TryGetStringField(TEXT("operation"), Operation) && Operation == TEXT("execute") &&
		Next->TryGetObjectField(TEXT("params"), Params) && Params)
	{
		(*Params)->SetStringField(Selector, Value);
	}
	TSharedPtr<FJsonObject> Whole = MakeShared<FJsonObject>();
	Whole->SetStringField(TEXT("operation"), TEXT("describe"));
	Whole->SetStringField(TEXT("capability"), Record.Id);
	TSharedPtr<FJsonObject> Member = MakeShared<FJsonObject>();
	Member->SetStringField(TEXT("selector"), Selector);
	Member->SetStringField(TEXT("value"), Value);
	// The other members by the action a describe of each takes. A count alone sent a caller that needed a sibling (a
	// pin's value after create_node) back to the whole family to learn its name. A family has 30 members at most.
	const FString* const Own = Record.DispatchByActions.Find(Value);
	TArray<FString> Others;
	for (const TPair<FString, FString>& Entry : Record.DispatchByActions)
	{
		if (!Own || !Entry.Value.Equals(*Own, ESearchCase::CaseSensitive)) Others.AddUnique(Entry.Value);
	}
	Member->SetArrayField(TEXT("otherMembers"), McpHandlerUtils::ToJsonStringArray(Others));
	Member->SetNumberField(TEXT("parametersOfOthers"), Dropped);
	if (Needs.Num() > 0) Member->SetArrayField(TEXT("required"), McpHandlerUtils::ToJsonStringArray(Needs));
	Member->SetObjectField(TEXT("wholeFamily"), Whole);
	Contract->SetObjectField(TEXT("member"), Member);
}
