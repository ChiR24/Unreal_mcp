// The GBNF rule builder for decoding grammars (see McpGatewayGrammar.h).

#include "MCP/Gateway/Grammar/McpGatewayGrammarRules.h"

#include "MCP/Gateway/Grammar/McpGatewayGrammarPattern.h"
#include "MCP/Gateway/Grammar/McpGatewayGrammarRanges.h"

#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpGatewayGrammar
{
namespace Detail
{
namespace
{
// A string's maxLength is spelled as a bounded repetition up to this; past it (the default length, code and prose) the
// string is unbounded in the grammar, since a runner unrolls a bound into that many rules, and the gateway holds it.
constexpr int32 MaxSpelledLength = 256;
// An array's maxItems likewise.
constexpr int32 MaxSpelledItems = 64;

// The JSON value and whitespace rules every grammar shares (llama.cpp's grammars/json.gbnf, whitespace bounded). No rule
// has an empty alternative (llama.cpp's own ws ::= | " " ...): XGrammar's parser refuses one, so optional is spelled ( )?.
const TCHAR* const JsonRules =
	TEXT("ws ::= (\" \" | \"\\n\" [ \\t]{0,20})?\n")
	TEXT("char ::= [^\"\\\\\\x7F\\x00-\\x1F] | \"\\\\\" ([\"\\\\/bfnrt] | \"u\" [0-9a-fA-F]{4})\n")
	TEXT("string ::= \"\\\"\" char* \"\\\"\"\n")
	TEXT("uint ::= [0-9] | [1-9] [0-9]{1,15}\n")
	TEXT("integer ::= \"-\"? uint\n")
	TEXT("unumber ::= uint (\".\" [0-9]+)? ([eE] [-+]? [0-9]+)?\n")
	TEXT("number ::= \"-\"? unumber\n")
	TEXT("boolean ::= \"true\" | \"false\"\n")
	TEXT("null ::= \"null\"\n")
	TEXT("value ::= object | array | string | number | boolean | null\n")
	TEXT("member ::= string ws \":\" ws value\n")
	TEXT("object ::= \"{\" ws (member (ws \",\" ws member)*)? ws \"}\"\n")
	TEXT("array ::= \"[\" ws (value (ws \",\" ws value)*)? ws \"]\"\n");

// A JSON value as compact JSON text.
FString JsonText(const TSharedPtr<FJsonValue>& Value)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	// Written as the one element of an array: not every 5.x writer writes a bare scalar at the top level (5.4 does not).
	FJsonSerializer::Serialize(TArray<TSharedPtr<FJsonValue>>{Value}, Writer);
	return Text.Mid(1, Text.Len() - 2);
}
} // namespace

// A GBNF literal holding Text exactly.
FString Literal(const FString& Text)
{
	FString Out = TEXT("\"");
	for (const TCHAR Ch : Text)
	{
		if (Ch == TEXT('"') || Ch == TEXT('\\')) Out.AppendChar(TEXT('\\'));
		if (Ch == TEXT('\n')) { Out += TEXT("\\n"); continue; }
		if (Ch == TEXT('\r')) { Out += TEXT("\\r"); continue; }
		if (Ch == TEXT('\t')) { Out += TEXT("\\t"); continue; }
		Out.AppendChar(Ch);
	}
	return Out + TEXT("\"");
}

FString FGrammar::Rule(const FString& Hint, const FString& Body)
{
	if (const FString* Known = ByBody.Find(Body)) return *Known;
	FString Name;
	for (const TCHAR Ch : Hint.ToLower())
	{
		Name.AppendChar(FChar::IsAlnum(Ch) ? Ch : TEXT('-'));
	}
	Name = Name.IsEmpty() ? FString(TEXT("v")) : Name.Left(40);
	FString Unique = Name;
	for (int32 Suffix = 2; Taken.Contains(Unique) || IsShared(Unique); ++Suffix) Unique = FString::Printf(TEXT("%s-%d"), *Name, Suffix);
	Taken.Add(Unique);
	ByBody.Add(Body, Unique);
	Rules.Add(TPair<FString, FString>(Unique, Body));
	return Unique;
}

FString FGrammar::Value(const TSharedPtr<FJsonObject>& Schema, const FString& Hint)
{
	if (!Schema.IsValid()) return TEXT("value");
	if (const TSharedPtr<FJsonValue> Const = Schema->TryGetField(TEXT("const")))
	{
		return Rule(Hint, Literal(JsonText(Const)));
	}
	const TArray<TSharedPtr<FJsonValue>>* Enum = nullptr;
	if (Schema->TryGetArrayField(TEXT("enum"), Enum) && Enum && Enum->Num() > 0)
	{
		TArray<FString> Alternatives;
		for (const TSharedPtr<FJsonValue>& Each : *Enum) Alternatives.AddUnique(Literal(JsonText(Each)));
		return Rule(Hint, FString::Join(Alternatives, TEXT(" | ")));
	}
	// anyOf and oneOf: a value of any branch (that only one oneOf branch matches is left to the gateway).
	for (const TCHAR* Combinator : {TEXT("anyOf"), TEXT("oneOf")})
	{
		const TArray<TSharedPtr<FJsonValue>>* Branches = nullptr;
		if (!Schema->TryGetArrayField(Combinator, Branches) || !Branches || Branches->Num() == 0) continue;
		TArray<FString> Alternatives;
		for (int32 At = 0; At < Branches->Num(); ++At)
		{
			const TSharedPtr<FJsonObject>* Branch = nullptr;
			Alternatives.AddUnique((*Branches)[At]->TryGetObject(Branch) && Branch ? Value(*Branch, FString::Printf(TEXT("%s-%d"), *Hint, At)) : FString(TEXT("value")));
		}
		return Alternatives.Num() == 1 ? Alternatives[0] : Rule(Hint, FString::Join(Alternatives, TEXT(" | ")));
	}
	TArray<FString> Types;
	const TArray<TSharedPtr<FJsonValue>>* TypeList = nullptr;
	FString OneType;
	if (Schema->TryGetArrayField(TEXT("type"), TypeList) && TypeList)
	{
		for (const TSharedPtr<FJsonValue>& Each : *TypeList) Types.Add(Each->AsString());
	}
	else if (Schema->TryGetStringField(TEXT("type"), OneType))
	{
		Types.Add(OneType);
	}
	if (Types.Num() == 0) return TEXT("value");
	TArray<FString> Alternatives;
	for (const FString& Type : Types) Alternatives.AddUnique(Typed(Schema, Type, Hint));
	return Alternatives.Num() == 1 ? Alternatives[0] : Rule(Hint, FString::Join(Alternatives, TEXT(" | ")));
}

FString FGrammar::Text(const FString& Root) const
{
	FString Out = FString::Printf(TEXT("root ::= %s\n"), *Root);
	for (const TPair<FString, FString>& Each : Rules) Out += FString::Printf(TEXT("%s ::= %s\n"), *Each.Key, *Each.Value);
	return Out + JsonRules;
}

bool FGrammar::IsShared(const FString& Name)
{
	static const TSet<FString> Shared = {TEXT("root"), TEXT("ws"), TEXT("char"), TEXT("string"), TEXT("uint"), TEXT("integer"),
		TEXT("unumber"), TEXT("number"), TEXT("boolean"), TEXT("null"), TEXT("value"), TEXT("member"), TEXT("object"), TEXT("array")};
	return Shared.Contains(Name);
}

FString FGrammar::Typed(const TSharedPtr<FJsonObject>& Schema, const FString& Type, const FString& Hint)
{
	if (Type == TEXT("string"))
	{
		// A pattern holds the value exactly where it is covered (a length bound beside it stays the gateway's).
		FString Pattern;
		if (Schema->TryGetStringField(TEXT("pattern"), Pattern))
		{
			const FString Matching = PatternString(Pattern);
			if (!Matching.IsEmpty()) return Rule(Hint + TEXT("-pattern"), Matching);
		}
		int32 MaxLength = 0;
		if (Schema->TryGetNumberField(TEXT("maxLength"), MaxLength) && MaxLength >= 0 && MaxLength <= MaxSpelledLength)
		{
			int32 MinLength = 0;
			Schema->TryGetNumberField(TEXT("minLength"), MinLength);
			return Rule(Hint + TEXT("-str"), FString::Printf(TEXT("\"\\\"\" char{%d,%d} \"\\\"\""), FMath::Clamp(MinLength, 0, MaxLength), MaxLength));
		}
		return TEXT("string");
	}
	if (Type == TEXT("integer") || Type == TEXT("number"))
	{
		const bool bInteger = Type == TEXT("integer");
		const FString Range = NumberRange(Schema, bInteger);
		if (Range.IsEmpty()) return bInteger ? TEXT("integer") : TEXT("number");
		return IsShared(Range) ? Range : Rule(Hint + TEXT("-range"), Range);
	}
	if (Type == TEXT("boolean")) return TEXT("boolean");
	if (Type == TEXT("null")) return TEXT("null");
	if (Type == TEXT("array")) return Array(Schema, Hint);
	if (Type == TEXT("object")) return Object(Schema, Hint);
	return TEXT("value");
}

FString FGrammar::Array(const TSharedPtr<FJsonObject>& Schema, const FString& Hint)
{
	const TSharedPtr<FJsonObject>* Items = nullptr;
	const FString Item = Schema->TryGetObjectField(TEXT("items"), Items) && Items ? Value(*Items, Hint + TEXT("-item")) : FString(TEXT("value"));
	int32 MinItems = 0;
	int32 MaxItems = -1;
	Schema->TryGetNumberField(TEXT("minItems"), MinItems);
	if (!Schema->TryGetNumberField(TEXT("maxItems"), MaxItems) || MaxItems > MaxSpelledItems) MaxItems = -1;
	MinItems = FMath::Max(0, MinItems);
	if (MaxItems == 0) return Rule(Hint, TEXT("\"[\" ws \"]\""));
	const FString Next = FString::Printf(TEXT("(ws \",\" ws %s)"), *Item);
	FString Rest;
	const int32 RestMin = FMath::Max(0, MinItems - 1);
	if (MaxItems < 0) Rest = RestMin == 0 ? Next + TEXT("*") : FString::Printf(TEXT("%s{%d,}"), *Next, RestMin);
	else if (MaxItems - 1 > 0) Rest = FString::Printf(TEXT("%s{%d,%d}"), *Next, FMath::Min(RestMin, MaxItems - 1), MaxItems - 1);
	const FString Elements = Rest.IsEmpty() ? Item : Item + TEXT(" ") + Rest;
	return Rule(Hint, MinItems == 0 ? FString::Printf(TEXT("\"[\" ws (%s)? ws \"]\""), *Elements)
		: FString::Printf(TEXT("\"[\" ws %s ws \"]\""), *Elements));
}

FString FGrammar::Object(const TSharedPtr<FJsonObject>& Schema, const FString& Hint)
{
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const bool bHasProperties = Schema->TryGetObjectField(TEXT("properties"), Properties) && Properties && (*Properties)->Values.Num() > 0;
	const TSharedPtr<FJsonValue> Additional = Schema->TryGetField(TEXT("additionalProperties"));
	const bool bClosed = Additional.IsValid() && Additional->Type == EJson::Boolean && !Additional->AsBool();
	const TSharedPtr<FJsonObject>* AdditionalSchema = nullptr;
	const bool bMap = Additional.IsValid() && Additional->Type == EJson::Object && Additional->TryGetObject(AdditionalSchema) && AdditionalSchema;
	if (!bClosed && !bMap && !bHasProperties) return TEXT("object");
	// An open object (not additionalProperties false) takes members beyond the declared ones, after them: of the
	// additionalProperties schema when it gives one, else any value.
	const FString Extra = bClosed ? FString() : Rule(Hint + TEXT("-extra"),
		FString::Printf(TEXT("string ws \":\" ws %s"), bMap ? *Value(*AdditionalSchema, Hint + TEXT("-extra-value")) : TEXT("value")));
	const FString MoreExtras = bClosed ? FString() : FString::Printf(TEXT("(ws \",\" ws %s)*"), *Extra);
	if (!bHasProperties) return Rule(Hint, bClosed ? FString(TEXT("\"{\" ws \"}\"")) : FString::Printf(TEXT("\"{\" ws (%s %s)? ws \"}\""), *Extra, *MoreExtras));
	TArray<FString> Required;
	for (const FString& Name : ReadStrings(Schema, TEXT("required")))
	{
		if ((*Properties)->HasField(Name)) Required.AddUnique(Name);
	}
	TArray<FString> Optional;
	for (const auto& Each : (*Properties)->Values)
	{
		const FString Name(*Each.Key);
		if (!Required.Contains(Name)) Optional.Add(Name);
	}
	TSet<FString> Group;
	for (const FString& Name : ReadStrings(Schema, TEXT("requiredOneOf")))
	{
		if ((*Properties)->HasField(Name)) Group.Add(Name);
	}
	if (Required.ContainsByPredicate([&Group](const FString& Name) { return Group.Contains(Name); })) Group.Reset();

	auto Member = [&](const FString& Name)
	{
		const TSharedPtr<FJsonObject>* Property = nullptr;
		(*Properties)->TryGetObjectField(Name, Property);
		return Rule(Hint + TEXT("-") + Name + TEXT("-kv"),
			FString::Printf(TEXT("%s ws \":\" ws %s"), *Literal(TEXT("\"") + Name + TEXT("\"")), *Value(Property ? *Property : nullptr, Hint + TEXT("-") + Name)));
	};
	// GroupAfter[i]: a group member is among Optional[i..].
	TArray<bool> GroupAfter;
	GroupAfter.Init(false, Optional.Num() + 1);
	for (int32 At = Optional.Num() - 1; At >= 0; --At) GroupAfter[At] = GroupAfter[At + 1] || Group.Contains(Optional[At]);
	TMap<FString, FString> Chains;
	// Chain(i, started, need): Optional[i..] each sent or not, a comma before one when a member came before.
	TFunction<FString(int32, bool, bool)> Chain = [&](int32 At, bool bStarted, bool bNeed) -> FString
	{
		const FString Key = FString::Printf(TEXT("%d-%d-%d"), At, bStarted ? 1 : 0, bNeed ? 1 : 0);
		if (const FString* Known = Chains.Find(Key)) return *Known;
		TArray<FString> Alternatives;
		if (At == Optional.Num())
		{
			if (bClosed) Alternatives.Add(TEXT("\"\""));
			else Alternatives.Add(bStarted ? MoreExtras : FString::Printf(TEXT("(%s %s)?"), *Extra, *MoreExtras));
		}
		else
		{
			if (!bNeed || GroupAfter[At + 1]) Alternatives.Add(Chain(At + 1, bStarted, bNeed));
			const bool bStillNeed = bNeed && !Group.Contains(Optional[At]);
			if (!bStillNeed || GroupAfter[At + 1])
			{
				Alternatives.Add(FString::Printf(TEXT("%s%s %s"), bStarted ? TEXT("ws \",\" ws ") : TEXT(""), *Member(Optional[At]), *Chain(At + 1, true, bStillNeed)));
			}
		}
		const FString Name = Rule(FString::Printf(TEXT("%s-opt%d%s%s"), *Hint, At, bStarted ? TEXT("s") : TEXT(""), bNeed ? TEXT("n") : TEXT("")),
			FString::Join(Alternatives, TEXT(" | ")));
		Chains.Add(Key, Name);
		return Name;
	};
	TArray<FString> Parts;
	for (int32 At = 0; At < Required.Num(); ++At) Parts.Add((At > 0 ? TEXT("ws \",\" ws ") : TEXT("")) + Member(Required[At]));
	if (Optional.Num() > 0) Parts.Add(Chain(0, Required.Num() > 0, Group.Num() > 0));
	else if (!bClosed) Parts.Add(MoreExtras); // the required members came first, so each extra takes a comma
	// The declared members in their order (the required ones always), then an open object's extra members.
	return Rule(Hint, FString::Printf(TEXT("\"{\" ws %s ws \"}\""), *FString::Join(Parts, TEXT(" "))));
}

TArray<FString> FGrammar::ReadStrings(const TSharedPtr<FJsonObject>& Schema, const TCHAR* Field)
{
	TArray<FString> Out;
	const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
	if (Schema->TryGetArrayField(Field, Values) && Values)
	{
		for (const TSharedPtr<FJsonValue>& Each : *Values) Out.Add(Each->AsString());
	}
	return Out;
}
} // namespace Detail
} // namespace McpGatewayGrammar
