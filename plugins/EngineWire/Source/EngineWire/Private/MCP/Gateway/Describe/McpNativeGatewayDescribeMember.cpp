// Copyright (c) 2025 EngineWire Contributors
// See McpNativeGatewayDescribeMember.h.
#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/Search/McpSearchWordCache.h"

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

// The selector's description is one line a member ("duration: Set a ..."): the head line and this member's.
FString MemberOfDescription(const FString& Description, const FString& Value)
{
	TArray<FString> Lines;
	Description.ParseIntoArrayLines(Lines, false);
	TArray<FString> Kept;
	for (int32 At = 0; At < Lines.Num(); ++At)
	{
		if (At == 0 || Lines[At].StartsWith(Value + TEXT(": "), ESearchCase::CaseSensitive)) Kept.Add(Lines[At]);
	}
	return Kept.Num() > 1 ? FString::Join(Kept, TEXT("\n")) : Description;
}
} // namespace

FString McpDescribedMember(const FMcpCapabilityRecord& Record, const FString& Action)
{
	if (Record.DispatchBySelector.IsEmpty() || Action.Equals(McpCapabilityPublicAction(Record), ESearchCase::CaseSensitive)) return FString();
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		if (Member.Value.Equals(Action, ESearchCase::CaseSensitive)) return Member.Key;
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
			(*View)->RemoveField(TEXT("requiredFor"));
			(*View)->RemoveField(TEXT("variantRequired"));
			if (Needs.Contains(Name)) (*View)->SetBoolField(TEXT("required"), true);
			if (Name == Selector)
			{
				if ((*View)->HasField(TEXT("enum"))) (*View)->SetArrayField(TEXT("enum"), OnlyThis);
				if ((*View)->TryGetStringField(TEXT("description"), Description)) (*View)->SetStringField(TEXT("description"), MemberOfDescription(Description, Value));
			}
			Kept.Add(Each);
		}
		Contract->SetArrayField(TEXT("parameters"), Kept);
	}
	// The schema's objects are the record's own: a new schema with a new properties map, the kept entries shared.
	const TSharedPtr<FJsonObject> Schema = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("inputSchema"));
	const TSharedPtr<FJsonObject> Properties = Schema.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("properties")) : nullptr;
	if (Properties.IsValid())
	{
		TSharedPtr<FJsonObject> KeptProperties = MakeShared<FJsonObject>();
		for (const auto& Property : Properties->Values)
		{
			const FString Name = McpJsonKey(Property.Key);
			const TSharedPtr<FJsonObject>* Body = nullptr;
			FString Description;
			if (!Reads(Name)) continue;
			if (Name == Selector && Property.Value.IsValid() && Property.Value->TryGetObject(Body) && Body)
			{
				TSharedPtr<FJsonObject> Own = MakeShared<FJsonObject>();
				Own->Values = (*Body)->Values;
				if (Own->HasField(TEXT("enum"))) Own->SetArrayField(TEXT("enum"), OnlyThis);
				if (Own->TryGetStringField(TEXT("description"), Description)) Own->SetStringField(TEXT("description"), MemberOfDescription(Description, Value));
				KeptProperties->SetObjectField(Name, Own);
				continue;
			}
			KeptProperties->SetField(Name, Property.Value);
		}
		TSharedPtr<FJsonObject> KeptSchema = MakeShared<FJsonObject>();
		KeptSchema->Values = Schema->Values;
		KeptSchema->SetObjectField(TEXT("properties"), KeptProperties);
		// What the member requires by name joins what every member does.
		TArray<TSharedPtr<FJsonValue>> Required;
		const TArray<TSharedPtr<FJsonValue>>* Had = nullptr;
		if (Schema->TryGetArrayField(TEXT("required"), Had) && Had) Required = *Had;
		for (const FString& Need : Needs)
		{
			const bool bHave = Required.ContainsByPredicate([&Need](const TSharedPtr<FJsonValue>& Have) { FString Held; return Have.IsValid() && Have->TryGetString(Held) && Held == Need; });
			if (!bHave && !Need.Contains(TEXT("|"))) Required.Add(MakeShared<FJsonValueString>(Need));
		}
		if (Required.Num() > 0) KeptSchema->SetArrayField(TEXT("required"), Required);
		Contract->SetObjectField(TEXT("inputSchema"), KeptSchema);
	}
	// Its own examples (an example names its member by the selector, or by the member's action), and those that name
	// no member; another member's example would show parameters this one does not read. The example its own record
	// wrote (routing.dispatchBy.examples) goes first, unless one already shows that call.
	TArray<TSharedPtr<FJsonValue>> OwnExamples;
	bool bShown = false;
	const TArray<TSharedPtr<FJsonValue>>* Examples = nullptr;
	if (Contract->TryGetArrayField(TEXT("examples"), Examples) && Examples)
	{
		for (const TSharedPtr<FJsonValue>& Each : *Examples)
		{
			const TSharedPtr<FJsonObject>* Example = nullptr;
			const TSharedPtr<FJsonObject>* Input = nullptr;
			FString Of;
			FString Action;
			const bool bInput = Each.IsValid() && Each->TryGetObject(Example) && Example && (*Example)->TryGetObjectField(TEXT("input"), Input) && Input;
			const bool bBySelector = bInput && (*Input)->TryGetStringField(Selector, Of);
			if (bInput && !bBySelector && (*Input)->TryGetStringField(TEXT("action"), Action)) Of = McpDescribedMember(Record, Action);
			if (!Of.IsEmpty() && !Of.Equals(Value, ESearchCase::CaseSensitive)) continue;
			OwnExamples.Add(Each);
			bShown = bShown || (bBySelector && !Of.IsEmpty());
		}
	}
	const TSharedPtr<FJsonObject>* Written = nullptr;
	if (!bShown && Record.DispatchByExamples.IsValid() && Record.DispatchByExamples->TryGetObjectField(Value, Written) && Written)
	{
		TSharedPtr<FJsonObject> First = MakeShared<FJsonObject>();
		First->SetObjectField(TEXT("input"), *Written);
		OwnExamples.Insert(MakeShared<FJsonValueObject>(First), 0);
	}
	if (OwnExamples.Num() > 0) Contract->SetArrayField(TEXT("examples"), OwnExamples);
	else Contract->RemoveField(TEXT("examples"));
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
	Member->SetNumberField(TEXT("otherMembers"), FMath::Max(0, Record.DispatchByActions.Num() - 1));
	Member->SetNumberField(TEXT("parametersOfOthers"), Dropped);
	if (Needs.Num() > 0) Member->SetArrayField(TEXT("required"), McpHandlerUtils::ToJsonStringArray(Needs));
	Member->SetObjectField(TEXT("wholeFamily"), Whole);
	Contract->SetObjectField(TEXT("member"), Member);
}

FString McpRequestedMember(const FMcpCapabilityRecord& Record, const TArray<FString>& ContentWords)
{
	if (Record.DispatchBySelector.IsEmpty() || ContentWords.Num() == 0) return FString();
	// Words every member answers to: the family's own name, its domain and its family. Copied: the word cache's
	// reference lasts until the next call.
	TArray<FString> Shared = McpSearchWordsOf(McpLastDottedSegment(Record.Id)).Words;
	Shared.Append(McpSearchWordsOf(Record.Domain).Words);
	Shared.Append(McpSearchWordsOf(Record.Family).Words);
	FString Best;
	int32 BestWeight = 0;
	bool bTied = false;
	for (const TPair<FString, FString>& Member : Record.DispatchByActions)
	{
		const TArray<FString>& Named = McpSearchWordsOf(Member.Value).Words;
		int32 Held = 0;
		int32 Own = 0;
		bool bBeyondVerb = false;
		for (const FString& Asked : ContentWords)
		{
			if (!Named.Contains(Asked)) continue;
			++Held;
			Own += Shared.Contains(Asked) ? 0 : 1;
			bBeyondVerb = bBeyondVerb || Asked != Named[0];
		}
		// Every word of its own past the verb must be asked for: "script" alone is not add_construction_script, and
		// "create modifier" is add_effect_modifier, not set_modifier_magnitude.
		bool bWhole = true;
		for (int32 At = 1; At < Named.Num(); ++At) bWhole = bWhole && (Shared.Contains(Named[At]) || ContentWords.Contains(Named[At]));
		const int32 Weight = Own > 0 && bBeyondVerb && bWhole ? Own * 64 + Held : 0;
		bTied = Weight > 0 && Weight == BestWeight ? true : Weight > BestWeight ? false : bTied;
		if (Weight > BestWeight)
		{
			Best = Member.Key;
			BestWeight = Weight;
		}
	}
	const FString* Action = BestWeight > 0 && !bTied ? Record.DispatchByActions.Find(Best) : nullptr;
	return Action && !Action->Equals(McpCapabilityPublicAction(Record), ESearchCase::CaseSensitive) ? Best : FString();
}

void McpPointRowAtMember(FJsonObject& Row, const FMcpCapabilityRecord& Record, const FString& Member)
{
	const FString* Action = Member.IsEmpty() ? nullptr : Record.DispatchByActions.Find(Member);
	const TSharedPtr<FJsonObject>* Next = nullptr;
	FString Operation;
	if (!Action || !Row.TryGetObjectField(TEXT("nextCall"), Next) || !Next || !(*Next)->TryGetStringField(TEXT("operation"), Operation) ||
		Operation != TEXT("describe"))
	{
		return;
	}
	(*Next)->RemoveField(TEXT("capability"));
	(*Next)->SetStringField(TEXT("tool"), Record.Parent);
	(*Next)->SetStringField(TEXT("action"), *Action);
}
