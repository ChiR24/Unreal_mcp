// McpGatewayGrammarTests.cpp — describe {grammar} on the live catalog (Grammar/McpGatewayGrammar.h): every capability's
// GBNF grammar is well formed as llama.cpp and XGrammar read it (each rule defined once, every name it uses defined,
// no empty alternative, root reaches every rule), and its JSON Schema names the call's members and requires the ones
// a call cannot go without.

#include "MCP/Gateway/Grammar/McpGatewayGrammar.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
// The rule names a GBNF body uses: bare words outside "literals" and [classes].
TArray<FString> GrammarTestNames(const FString& Body)
{
	TArray<FString> Names;
	for (int32 At = 0; At < Body.Len();)
	{
		const TCHAR C = Body[At];
		if (C == TEXT('"') || C == TEXT('['))
		{
			const TCHAR Close = C == TEXT('"') ? TEXT('"') : TEXT(']');
			for (++At; At < Body.Len() && Body[At] != Close; ++At)
			{
				if (Body[At] == TEXT('\\')) ++At;
			}
			++At;
		}
		else if (C == TEXT('{'))
		{
			while (At < Body.Len() && Body[At] != TEXT('}')) ++At;
		}
		else if (FChar::IsAlpha(C))
		{
			const int32 From = At;
			while (At < Body.Len() && (FChar::IsAlnum(Body[At]) || Body[At] == TEXT('-') || Body[At] == TEXT('_'))) ++At;
			Names.Add(Body.Mid(From, At - From));
		}
		else
		{
			++At;
		}
	}
	return Names;
}

// An empty alternative: | at the start or end of a body or a group, or two in a row, outside literals and classes.
bool GrammarTestHasEmptyAlternative(const FString& Body)
{
	TCHAR Last = TEXT('(');
	for (int32 At = 0; At < Body.Len(); ++At)
	{
		const TCHAR C = Body[At];
		if (C == TEXT('"') || C == TEXT('['))
		{
			const TCHAR Close = C == TEXT('"') ? TEXT('"') : TEXT(']');
			for (++At; At < Body.Len() && Body[At] != Close; ++At)
			{
				if (Body[At] == TEXT('\\')) ++At;
			}
			Last = TEXT('x');
			continue;
		}
		if (FChar::IsWhitespace(C)) continue;
		if (C == TEXT('|') && (Last == TEXT('|') || Last == TEXT('('))) return true;
		if (C == TEXT(')') && Last == TEXT('|')) return true;
		Last = C;
	}
	return Last == TEXT('|');
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpGatewayGrammarTest,
	"EngineWire.Gateway.Grammar",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpGatewayGrammarTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCapabilityStore& Store = FMcpCapabilityStore::Get();
	if (!TestTrue(TEXT("capability store is ready"), Store.IsReady())) return false;
	// The JSON rules every grammar carries, used or not.
	const TSet<FString> Shared = {TEXT("ws"), TEXT("char"), TEXT("string"), TEXT("uint"), TEXT("integer"), TEXT("unumber"), TEXT("number"),
		TEXT("boolean"), TEXT("null"), TEXT("value"), TEXT("member"), TEXT("object"), TEXT("array")};
	int32 Bad = 0;
	for (const FMcpCapabilityRecord& Record : Store.GetRecords())
	{
		const FString Gbnf = McpGatewayGrammar::ExecuteGbnf(Record);
		TArray<FString> Lines;
		Gbnf.ParseIntoArrayLines(Lines);
		TMap<FString, FString> Rules;
		FString Problem;
		for (const FString& Line : Lines)
		{
			FString Name, Body;
			if (!Line.Split(TEXT(" ::= "), &Name, &Body)) { Problem = TEXT("a line that is no rule: ") + Line; break; }
			if (Rules.Contains(Name)) { Problem = TEXT("rule defined twice: ") + Name; break; }
			if (GrammarTestHasEmptyAlternative(Body)) { Problem = TEXT("empty alternative in ") + Name; break; }
			Rules.Add(Name, Body);
		}
		if (Problem.IsEmpty() && !Rules.Contains(TEXT("root"))) Problem = TEXT("no root rule");
		// Every name used is defined, and root reaches every rule (none is dead text a runner compiles for nothing).
		TSet<FString> Reached;
		TArray<FString> Open = {TEXT("root")};
		while (Problem.IsEmpty() && Open.Num() > 0)
		{
			const FString Name = Open.Pop();
			if (Reached.Contains(Name)) continue;
			Reached.Add(Name);
			for (const FString& Used : GrammarTestNames(Rules.FindRef(Name)))
			{
				if (!Rules.Contains(Used)) { Problem = FString::Printf(TEXT("%s uses undefined %s"), *Name, *Used); break; }
				Open.Add(Used);
			}
		}
		if (Problem.IsEmpty())
		{
			for (const auto& Rule : Rules)
			{
				if (!Reached.Contains(Rule.Key) && !Shared.Contains(Rule.Key))
				{
					Problem = TEXT("unreachable rule ") + Rule.Key;
					break;
				}
			}
		}

		const TSharedPtr<FJsonObject> Schema = McpGatewayGrammar::ExecuteJsonSchema(Record);
		const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (Problem.IsEmpty() && !(Schema.IsValid() && Schema->TryGetArrayField(TEXT("required"), Required) && Required &&
			Schema->TryGetObjectField(TEXT("properties"), Properties) && Properties))
		{
			Problem = TEXT("schema without properties and required");
		}
		if (Problem.IsEmpty())
		{
			for (const TCHAR* Member : {TEXT("operation"), TEXT("capability"), TEXT("params")})
			{
				if (!Required->ContainsByPredicate([Member](const TSharedPtr<FJsonValue>& V) { return V->AsString() == Member; }))
				{
					Problem = FString::Printf(TEXT("schema does not require %s"), Member);
				}
			}
			FString Fixed;
			const TSharedPtr<FJsonObject>* Capability = nullptr;
			if ((*Properties)->TryGetObjectField(TEXT("capability"), Capability) && Capability) (*Capability)->TryGetStringField(TEXT("const"), Fixed);
			if (Fixed != Record.Id) Problem = TEXT("schema does not fix capability to the record's id");
			// Both forms carry consent alike: required for a capability that asks for it, optional for one a parameter
			// raises (the GBNF member then inside ( )?), absent otherwise.
			const bool bConsentInGbnf = Gbnf.Contains(TEXT("\"\\\"consent\\\"\""));
			const bool bOptionalInGbnf = Gbnf.Contains(TEXT("(ws \",\" ws \"\\\"consent\\\"\""));
			const bool bConsentInSchema = (*Properties)->HasField(TEXT("consent"));
			const bool bConsentRequired = Required->ContainsByPredicate([](const TSharedPtr<FJsonValue>& V) { return V->AsString() == TEXT("consent"); });
			if (bConsentInGbnf != bConsentInSchema || (bConsentInGbnf && bOptionalInGbnf == bConsentRequired))
			{
				Problem = TEXT("gbnf and schema disagree on consent");
			}
		}
		if (!Problem.IsEmpty() && ++Bad <= 20)
		{
			AddError(FString::Printf(TEXT("%s: %s"), *Record.Id, *Problem));
		}
	}
	TestEqual(TEXT("every capability's grammar and schema are well formed"), Bad, 0);

	// ValueGbnf of a closed object with a required string, an optional enum and an integer floor of 0.
	TSharedPtr<FJsonObject> Schema;
	const FString Text = TEXT("{\"type\":\"object\",\"additionalProperties\":false,\"required\":[\"name\"],\"properties\":{")
		TEXT("\"name\":{\"type\":\"string\",\"maxLength\":8},\"mode\":{\"enum\":[\"fast\",\"slow\"]},\"count\":{\"type\":\"integer\",\"minimum\":0}}}");
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Schema);
	const FString Value = McpGatewayGrammar::ValueGbnf(Schema);
	TestTrue(TEXT("a bounded string is a bounded repetition"), Value.Contains(TEXT("char{0,8}")));
	TestTrue(TEXT("an enum is its literals"), Value.Contains(TEXT("\"\\\"fast\\\"\" | \"\\\"slow\\\"\"")));
	TestTrue(TEXT("minimum 0 takes no minus sign"), Value.Contains(TEXT("\"\\\"count\\\"\" ws \":\" ws uint")));

	// An open object keeps its declared members, the required ones always, and takes extra members only after them; an
	// anyOf is any of its branches.
	TSharedPtr<FJsonObject> OpenSchema;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"type\":\"object\",\"required\":[\"name\"],\"properties\":{")
		TEXT("\"name\":{\"type\":\"string\"},\"size\":{\"anyOf\":[{\"type\":\"integer\"},{\"enum\":[\"auto\"]}]}}}")), OpenSchema);
	const FString Open = McpGatewayGrammar::ValueGbnf(OpenSchema);
	TestTrue(TEXT("an open object is not any object"), !Open.Contains(TEXT("| object")));
	TestTrue(TEXT("an open object's extras are members after the declared ones"),
		Open.Contains(TEXT("v-extra ::= string ws \":\" ws value\n")) && Open.Contains(TEXT("v-opt1s ::= (ws \",\" ws v-extra)*\n")));
	TestTrue(TEXT("its required member comes first"), Open.Contains(TEXT("v ::= \"{\" ws v-name-kv v-opt0s ws \"}\"\n")));
	TestTrue(TEXT("the optional member is before the extras"), Open.Contains(TEXT("v-opt0s ::= v-opt1s | ws \",\" ws v-size-kv v-opt1s\n")));
	TestTrue(TEXT("an anyOf is its branches"),
		Open.Contains(TEXT("v-size ::= integer | v-size-1\n")) && Open.Contains(TEXT("v-size-1 ::= \"\\\"auto\\\"\"\n")));

	// Ranges: an integer in 1..64 split by digit count, a number in 0..1 (1 only as 1, 1.0, 1.00...), and -1..1 by sign.
	auto Range = [](const TCHAR* Bounds)
	{
		TSharedPtr<FJsonObject> Bounded;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Bounds)), Bounded);
		return McpGatewayGrammar::ValueGbnf(Bounded);
	};
	TestTrue(TEXT("an integer range is split by digit count"),
		Range(TEXT("{\"type\":\"integer\",\"minimum\":1,\"maximum\":64}")).Contains(TEXT("([1-9] | ([1-5] [0-9] | \"6\" [0-4]))")));
	TestTrue(TEXT("a number range holds the fraction at its top"),
		Range(TEXT("{\"type\":\"number\",\"minimum\":0,\"maximum\":1}")).Contains(TEXT("(\"0\" (\".\" [0-9]+)? | \"1\" (\".\" \"0\"+)?)")));
	TestTrue(TEXT("a range across 0 is split by sign"),
		Range(TEXT("{\"type\":\"integer\",\"minimum\":-1,\"maximum\":1}")).Contains(TEXT("(\"-\" [0-1] | [0-1])")));
	TestTrue(TEXT("a fractional bound is held digit by digit"),
		Range(TEXT("{\"type\":\"number\",\"minimum\":0.05,\"maximum\":0.95}")).Contains(TEXT("\"0\" \".\" ")));
	// Patterns (each text checked against the regex with XGrammar on random strings by the reference this was ported from).
	TestTrue(TEXT("an anchored pattern is its regular grammar"),
		Range(TEXT("{\"type\":\"string\",\"pattern\":\"^#[0-9a-fA-F]{6}$\"}")).Contains(TEXT("\"\\\"\" ([#] ([0-9a-fA-F]){6}) \"\\\"\"")));
	TestTrue(TEXT("a shorthand and a bounded repeat"),
		Range(TEXT("{\"type\":\"string\",\"pattern\":\"^v\\\\d{1,3}$\"}")).Contains(TEXT("\"\\\"\" ([v] ([0-9]){1,3}) \"\\\"\"")));
	TestTrue(TEXT("a negated class takes JSON escapes of what it allows"),
		Range(TEXT("{\"type\":\"string\",\"pattern\":\"^[^\\\"\\\\\\\\]*$\"}")).Contains(
			TEXT("(([^\"\\x5C\"\\\\\\x7F\\x00-\\x1F] | \"\\\\\" ([/bfnrt] | \"u\" [0-9a-fA-F]{4}))*)")));
	TestTrue(TEXT("an unanchored pattern matches anywhere"),
		Range(TEXT("{\"type\":\"string\",\"pattern\":\"abc\"}")).Contains(TEXT("\"\\\"\" char* ([a] [b] [c]) char* \"\\\"\"")));
	TestTrue(TEXT("a backreference leaves a plain string"),
		Range(TEXT("{\"type\":\"string\",\"pattern\":\"(a)\\\\1\"}")).StartsWith(TEXT("root ::= string")));
	TestTrue(TEXT("minimum above maximum leaves the plain type"),
		Range(TEXT("{\"type\":\"integer\",\"minimum\":5,\"maximum\":1}")).StartsWith(TEXT("root ::= integer")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
