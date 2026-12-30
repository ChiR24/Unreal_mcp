// Copyright (c) 2025 EngineWire Contributors
//
// describe with maxBytes: a contract longer than its caller asked for loses what a call can be made without, in this order and only
// until it fits, and says so in leftOut. Of 289 describes that gave a limit within nine days two in three came back longer, by
// 690,000 characters together and without a word of it: only a family past the limit had been shortened, to its index.

#include "MCP/Gateway/Describe/McpNativeGatewayDescribeFamily.h"

#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "MCP/Protocol/McpJsonRpcReplyCompaction.h"
#include "MCP/Protocol/McpJsonRpcReplyFields.h"

namespace DescribeFitParts // named: a unity blob merges files, and anonymous helper names collide
{
using namespace McpJsonRpcReplyFields; // each change is made on a copy: a contract shares its parts with the record

// Value with every description in it, at any depth, in brief: whole sentences, for half a one of a parameter misleads.
TSharedPtr<FJsonValue> InBrief(const TSharedPtr<FJsonValue>& Value, int32 Most)
{
	if (const TSharedPtr<FJsonObject> Object = AsObject(Value))
	{
		const TSharedPtr<FJsonObject> Out = Copy(Object);
		for (auto& Field : Out->Values)
		{
			const bool bText = McpJsonKey(Field.Key) == TEXT("description") && Field.Value.IsValid() && Field.Value->Type == EJson::String;
			Field.Value = bText ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueString>(McpOneLineSummary(Field.Value->AsString(), Most))) : InBrief(Field.Value, Most);
		}
		return MakeShared<FJsonValueObject>(Out);
	}
	const FJsonArray* List = nullptr;
	if (!Value.IsValid() || !Value->TryGetArray(List)) return Value;
	FJsonArray Rows;
	for (const TSharedPtr<FJsonValue>& Each : *List) Rows.Add(InBrief(Each, Most));
	return MakeShared<FJsonValueArray>(Rows);
}

// Object's list Field, each row as Change makes it.
void EachRow(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, TFunctionRef<TSharedPtr<FJsonObject>(const TSharedPtr<FJsonObject>&)> Change)
{
	FJsonArray Rows;
	if (const FJsonArray* Listed = ArrayField(Object, Field))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Listed)
		{
			const TSharedPtr<FJsonObject> Row = AsObject(Each);
			Rows.Add(Row.IsValid() ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueObject>(Change(Row))) : Each);
		}
		Object->SetArrayField(Field, Rows);
	}
}

void NameOutputs(const TSharedPtr<FJsonObject>& Contract)
{
	const TSharedPtr<FJsonObject> Schema = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("outputSchema"));
	const TSharedPtr<FJsonObject> Fields = Schema.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Schema, TEXT("properties")) : nullptr;
	if (!Fields.IsValid()) return;
	TArray<FString> Names;
	for (const auto& Field : Fields->Values)
	{
		const FString Name = McpJsonKey(Field.Key);
		if (Name != TEXT("success") && Name != TEXT("message") && Name != TEXT("details")) Names.Add(Name);
	}
	Contract->SetStringField(TEXT("outputs"), FString::Join(Names, TEXT(", ")));
	Contract->RemoveField(TEXT("outputSchema"));
}

// The example with the shortest input, without its answer: a call that can be sent. Nor its title: that is the summary as a rule, dropped
// from the reply as the same, and once the summary is cut it brought the whole of it back.
void OneExample(const TSharedPtr<FJsonObject>& Contract)
{
	TSharedPtr<FJsonObject> Shortest;
	int32 Least = MAX_int32;
	const FJsonArray* const Examples = ArrayField(Contract, TEXT("examples"));
	for (int32 At = 0; Examples && At < Examples->Num(); ++At)
	{
		int32 Chars = 0;
		const TSharedPtr<FJsonObject> Example = AsObject((*Examples)[At]);
		const TSharedPtr<FJsonObject> Input = Example.IsValid() ? McpHandlerUtils::GetObjectFieldOrNull(Example, TEXT("input")) : nullptr;
		if (Input.IsValid() && McpSearchSupport::RenderedLength(Input, Chars) && Chars < Least)
		{
			Least = Chars;
			Shortest = Without(Without(Example, TEXT("output")), TEXT("title"));
		}
	}
	if (Shortest.IsValid()) Contract->SetArrayField(TEXT("examples"), FJsonArray{MakeShared<FJsonValueObject>(Shortest)});
}

// The other members' rows of a family, or of a member's own contract, without what each takes.
void NameMembers(const TSharedPtr<FJsonObject>& Contract)
{
	const auto Brief = [](const TSharedPtr<FJsonObject>& Row) { return Without(Without(Row, TEXT("params")), TEXT("required")); };
	EachRow(Contract, TEXT("members"), Brief);
	if (const TSharedPtr<FJsonObject> Member = McpHandlerUtils::GetObjectFieldOrNull(Contract, TEXT("member")))
	{
		const TSharedPtr<FJsonObject> Own = Copy(Member);
		EachRow(Own, TEXT("otherMembers"), [&Brief](const TSharedPtr<FJsonObject>& Row) { return Without(Brief(Row), TEXT("nextCall")); });
		Contract->SetObjectField(TEXT("member"), Own);
	}
}

// The input schema's words for a parameter stay the same as the list's, so the reply as sent holds them once.
void ShortenTexts(const TSharedPtr<FJsonObject>& Contract, int32 Most)
{
	FString Summary;
	if (Contract->TryGetStringField(TEXT("summary"), Summary)) Contract->SetStringField(TEXT("summary"), McpOneLineSummary(Summary, Most));
	for (const TCHAR* Field : {TEXT("parameters"), TEXT("schema"), TEXT("inputSchema"), TEXT("member"), TEXT("members")})
	{
		if (const TSharedPtr<FJsonValue> Value = Contract->TryGetField(Field)) Contract->SetField(Field, InBrief(Value, Most));
	}
}
} // namespace DescribeFitParts

void McpFitContract(const TSharedPtr<FJsonObject>& Contract, int32 MaxChars)
{
	using namespace DescribeFitParts;
	const auto Length = [&Contract]() { int32 Chars = 0; return McpSearchSupport::RenderedLength(McpJsonRpcReply::MakeCompactReply(Contract), Chars) ? Chars : 0; };
	const TSharedPtr<FJsonObject> Whole = Copy(Contract);
	const int32 Was = Length();
	TArray<FString> Left;
	const auto Leave = [&](const TCHAR* What, TFunctionRef<void()> Cut)
	{
		const int32 Before = Length();
		if (Before <= MaxChars) return;
		Cut();
		if (Length() >= Before) return;
		Left.AddUnique(What);
		Contract->SetStringField(TEXT("leftOut"), FString::Printf(TEXT("To come near maxBytes %d: %s. The same describe without maxBytes has all of it."), MaxChars, *FString::Join(Left, TEXT("; "))));
	};
	Leave(TEXT("when to use it, what it costs and where it is filed"), [&] {
		for (const TCHAR* Field : {TEXT("whenToUse"), TEXT("whenNotToUse"), TEXT("planners"), TEXT("composes"), TEXT("cost"), TEXT("behavior"), TEXT("policy"),
			TEXT("domain"), TEXT("family"), TEXT("intent"), TEXT("parentTool"), TEXT("catalogRevision")}) Contract->RemoveField(Field);
	});
	Leave(TEXT("the types of its output (outputs names the fields)"), [&] { NameOutputs(Contract); });
	Leave(TEXT("all but one example"), [&] { OneExample(Contract); });
	Leave(TEXT("what the other members take"), [&] { NameMembers(Contract); });
	for (const int32 Most : {1600, 800, 400, 200})
	{
		Leave(TEXT("the ends of its longer texts"), [&] { ShortenTexts(Contract, Most); });
	}
	if (Length() > Was * 9 / 10) Contract->Values = Whole->Values; // so little saves nobody a thing, and what is missing may be asked for again
}
