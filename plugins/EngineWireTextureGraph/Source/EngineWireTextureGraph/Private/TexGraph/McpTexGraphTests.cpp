// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraph.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTexGraphTest, "EngineWire.Character.TextureGraph", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool TgCompile(const TCHAR* Json, McpTexGraph::FCompiled& Out, FString& Code, FString& Why)
{
	TSharedPtr<FJsonObject> Payload;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Payload) || !Payload.IsValid())
	{
		Code = TEXT("JSON");
		return false;
	}
	TArray<McpTexGraph::FNodeSpec> Nodes;
	return McpTexGraph::Parse(Payload, Nodes, Code, Why) && McpTexGraph::Compile(Nodes, Out, Code, Why);
}

int32 TgPlace(const McpTexGraph::FCompiled& C, const TCHAR* Id)
{
	return C.Order.IndexOfByPredicate([&](const McpTexGraph::FNodeSpec& S) { return S.Id == Id; });
}
} // namespace

bool FMcpTexGraphTest::RunTest(const FString&)
{
	FString Code, Why;
	// Given out of order: the output first, its sources after. Kahn puts every source before its users.
	{
		McpTexGraph::FCompiled C;
		const bool bOk = TgCompile(TEXT(R"({"nodes":[
			{"id":"out","type":"Output","name":"BaseColor","inputs":{"Source":"mix"}},
			{"id":"mix","type":"Blend","inputs":{"Background":"a","Foreground":"b"}},
			{"id":"a","type":"Color","params":{"Color":{"r":1,"g":0,"b":0}}},
			{"id":"b","type":"Noise"}]})"), C, Code, Why);
		// The lookups below index by place, so a node missing from the order ends the test rather than reading out of range.
		const int32 Out = TgPlace(C, TEXT("out"));
		const int32 A = TgPlace(C, TEXT("a"));
		if (!TestTrue(TEXT("a simple graph compiles, every node placed"), bOk && Out != INDEX_NONE && A != INDEX_NONE)) return false;
		TestTrue(TEXT("sources before the blend"), A < TgPlace(C, TEXT("mix")) && TgPlace(C, TEXT("b")) < TgPlace(C, TEXT("mix")));
		TestTrue(TEXT("blend before the output"), TgPlace(C, TEXT("mix")) < Out);
		TestEqual(TEXT("three waves"), C.Waves[Out], 2);
		TestEqual(TEXT("colour as the pin's text"), C.Order[A].Params.FindRef(TEXT("Color")), FString(TEXT("(R=1.0,G=0.0,B=0.0,A=1.0)")));
	}
	// A cycle is named as the loop itself, in data order, not only detected.
	{
		McpTexGraph::FCompiled C;
		const bool bOk = TgCompile(TEXT(R"({"nodes":[
			{"id":"src","type":"Noise"},
			{"id":"p","type":"Blend","inputs":{"Background":"src","Foreground":"r"}},
			{"id":"q","type":"Levels","inputs":{"Input":"p"}},
			{"id":"r","type":"Levels","inputs":{"Input":"q"}},
			{"id":"out","type":"Output","inputs":{"Source":"r"}}]})"), C, Code, Why);
		TestFalse(TEXT("a cycle is refused"), bOk);
		TestEqual(TEXT("as GRAPH_CYCLE"), Code, FString(TEXT("GRAPH_CYCLE")));
		TestTrue(TEXT("the loop named in data order"), Why.Contains(TEXT("p -> q -> r -> p")) || Why.Contains(TEXT("q -> r -> p -> q")) || Why.Contains(TEXT("r -> p -> q -> r")));
		TestFalse(TEXT("the source is not on the loop"), Why.Contains(TEXT("src")));
	}
	// Dead code is dropped; equal subexpressions are built once, and that merge carries on to their users.
	{
		McpTexGraph::FCompiled C;
		const bool bOk = TgCompile(TEXT(R"({"nodes":[
			{"id":"n1","type":"Noise","params":{"Scale":4}},
			{"id":"n2","type":"Noise","params":{"Scale":4}},
			{"id":"n3","type":"Noise","params":{"Scale":8}},
			{"id":"l1","type":"Levels","inputs":{"Input":"n1"}},
			{"id":"l2","type":"Levels","inputs":{"Input":"n2"}},
			{"id":"unused","type":"Levels","inputs":{"Input":"n3"}},
			{"id":"m","type":"Blend","inputs":{"Background":"l1","Foreground":"l2"}},
			{"id":"o1","type":"Output","name":"Roughness","inputs":{"Source":"m"}},
			{"id":"o2","type":"Output","name":"Height","inputs":{"Source":"l2"}}]})"), C, Code, Why);
		const int32 O2 = TgPlace(C, TEXT("o2"));
		if (!TestTrue(TEXT("compiles, o2 placed"), bOk && O2 != INDEX_NONE)) return false;
		TestTrue(TEXT("unused and its source dead"), C.Dead.Contains(TEXT("unused")) && C.Dead.Contains(TEXT("n3")));
		TestEqual(TEXT("n2 merged into n1"), C.Merged.FindRef(TEXT("n2")), FString(TEXT("n1")));
		TestEqual(TEXT("l2 merged into l1 once its input is"), C.Merged.FindRef(TEXT("l2")), FString(TEXT("l1")));
		TestEqual(TEXT("five nodes built"), C.Order.Num(), 5);
		TestEqual(TEXT("o2 reads l1"), C.Order[O2].Inputs.FindRef(TEXT("Source")).Node, FString(TEXT("l1")));
		TestEqual(TEXT("outputs never merge"), TgPlace(C, TEXT("o1")) != INDEX_NONE && TgPlace(C, TEXT("o2")) != INDEX_NONE, true);
	}
	// Refusals: unknown source, no output, two outputs of one name, a malformed id.
	{
		McpTexGraph::FCompiled C;
		TestFalse(TEXT("unknown source"), TgCompile(TEXT(R"({"nodes":[{"id":"o","type":"Output","inputs":{"Source":"ghost"}}]})"), C, Code, Why));
		TestEqual(TEXT("as UNKNOWN_NODE"), Code, FString(TEXT("UNKNOWN_NODE")));
		TestFalse(TEXT("no output"), TgCompile(TEXT(R"({"nodes":[{"id":"n","type":"Noise"}]})"), C, Code, Why));
		TestEqual(TEXT("as NO_OUTPUT"), Code, FString(TEXT("NO_OUTPUT")));
		TestFalse(TEXT("one name twice"), TgCompile(TEXT(R"({"nodes":[{"id":"n","type":"Noise"},{"id":"a","type":"Output","name":"X","inputs":{"Source":"n"}},{"id":"b","type":"Output","name":"X","inputs":{"Source":"n"}}]})"), C, Code, Why));
		TestEqual(TEXT("as DUPLICATE_OUTPUT"), Code, FString(TEXT("DUPLICATE_OUTPUT")));
		TestFalse(TEXT("bad id"), TgCompile(TEXT(R"({"nodes":[{"id":"a.b","type":"Noise"}]})"), C, Code, Why));
		TestEqual(TEXT("as INVALID_ARGUMENT"), Code, FString(TEXT("INVALID_ARGUMENT")));
	}
	// Every name that becomes an engine name is bounded before one is made: a type, an output name, a pin, a literal and a
	// source pin each refused as INVALID_ARGUMENT naming its field, never echoing the long value.
	{
		McpTexGraph::FCompiled C;
		const FString Long = FString::ChrN(1100, TEXT('x'));
		const auto Refused = [&](const TCHAR* What, const FString& Node, const TCHAR* Field)
		{
			const FString Json = FString::Printf(TEXT(R"({"nodes":[{"id":"n","type":"Noise"},%s]})"), *Node);
			TestFalse(What, TgCompile(*Json, C, Code, Why));
			TestEqual(FString(What) + TEXT(" as INVALID_ARGUMENT"), Code, FString(TEXT("INVALID_ARGUMENT")));
			TestTrue(FString(What) + TEXT(" names ") + Field, Why.Contains(Field) && !Why.Contains(Long.Left(100)));
		};
		Refused(TEXT("an 1100-character type"), FString::Printf(TEXT(R"({"id":"o","type":"%s"})"), *Long), TEXT("nodes[1].type"));
		Refused(TEXT("a type with a dot"), TEXT(R"({"id":"o","type":"TG.Output"})"), TEXT("nodes[1].type"));
		Refused(TEXT("a 65-character name"), FString::Printf(TEXT(R"({"id":"o","type":"Output","name":"%s","inputs":{"Source":"n"}})"), *FString::ChrN(65, TEXT('N'))), TEXT("nodes[1].name"));
		Refused(TEXT("an 1100-character pin"), FString::Printf(TEXT(R"({"id":"o","type":"Output","params":{"%s":1},"inputs":{"Source":"n"}})"), *Long), TEXT("nodes[1].params"));
		Refused(TEXT("an 1100-character literal"), FString::Printf(TEXT(R"({"id":"o","type":"Output","params":{"Pin":"%s"},"inputs":{"Source":"n"}})"), *Long), TEXT("nodes[1].params.Pin"));
		Refused(TEXT("an 1100-character input"), FString::Printf(TEXT(R"({"id":"o","type":"Output","inputs":{"%s":"n"}})"), *Long), TEXT("nodes[1].inputs"));
		Refused(TEXT("an 1100-character source pin"), FString::Printf(TEXT(R"({"id":"o","type":"Output","inputs":{"Source":"n.%s"}})"), *Long), TEXT("nodes[1].inputs.Source"));
		TestTrue(TEXT("a 64-character name and a named source pin compile"),
			TgCompile(*FString::Printf(TEXT(R"({"nodes":[{"id":"n","type":"Noise"},{"id":"o","type":"Output","name":"%s","inputs":{"Source":"n.Output"}}]})"), *FString::ChrN(64, TEXT('N'))), C, Code, Why));
	}
	return true;
}
#endif
