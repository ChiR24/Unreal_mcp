#include "Core/Security/McpReplyScope.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateReplyScopeTest, "EngineWire.PathGate.ReplyScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A reply written with {A}, {B} and {R} for Team A's folder, Team B's and the folder above both ({r}: that one under
// /Game, as a mirror folder spells it).
struct FReplyText
{
	const FMcpPathGateFixture& Fixture;

	FString Fill(const FString& Text) const
	{
		constexpr ESearchCase::Type Exact = ESearchCase::CaseSensitive;
		return Text.Replace(TEXT("{A}"), *Fixture.TeamA, Exact).Replace(TEXT("{B}"), *Fixture.TeamB, Exact)
			.Replace(TEXT("{R}"), *Fixture.Root, Exact).Replace(TEXT("{r}"), *FMcpPathGateFixture::Relative(Fixture.Root), Exact);
	}

	TSharedPtr<FJsonObject> Json(const FString& Text) const
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Fill(Text)), Object);
		return Object;
	}

	static FString Write(const TSharedPtr<FJsonObject>& Object)
	{
		FString Out;
		FJsonSerializer::Serialize(Object.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
		return Out;
	}
};
} // namespace

// A reply to Team A as the funnel confines it: what names Team B's content goes (a list entry whole, a field keyed by
// it, a path inside a value replaced), and its own content, the engine's, the folders above its own and what it named
// itself stay. A list entry that says which content it is (its path) is decided by that: Team A's own actor stays with
// its class of other content replaced. A play-in-editor copy and an actor's own file count as their map.
bool FMcpPathGateReplyScopeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpPathGateFixture Fixture;
	const FReplyText Reply{Fixture};
	const FString Shown = McpReplyScope::Placeholder;

	const TSharedPtr<FJsonObject> Listing = Reply.Json(TEXT(R"({
		"assets": ["{A}/SM_A", "{B}/SM_B", "/Engine/BasicShapes/Cube.Cube", "{R}", "/Game"],
		"actors": [
			{"name": "A1", "path": "{A}/Maps/L_A.L_A:PersistentLevel.A1"},
			{"name": "B1", "path": "{B}/Maps/L_B.L_B:PersistentLevel.B1", "location": [1, 2, 3]},
			{"name": "A2", "path": "{A}/Maps/L_A.L_A:PersistentLevel.A2", "class": "{B}/BP_B.BP_B_C"},
			{"name": "A3", "path": "{A}/BP_A", "references": ["{B}/M_B", "{A}/M_A"]},
			{"name": "B2", "package": "/Game/__ExternalActors__/{r}/TeamB/Maps/L_B/1/AB/XYZ"},
			{"name": "A4", "package": "/Game/__ExternalActors__/{r}/TeamA/Maps/L_A/1/AB/XYZ"},
			{"name": "A5", "path": "{A}/Maps/L_A.L_A:PersistentLevel.A5", "class": "{R}/Shared/BP_Door.BP_Door_C"},
			{"name": "N1", "label": "{B}/BP_B.BP_B_C"}
		],
		"byPath": {"{B}/SM_B": 1, "{A}/SM_A": 2},
		"worldName": "{B}/Maps/L_B",
		"parent": "Material'{B}/M_B.M_B'",
		"climb": "{A}/../TeamB/SM_B",
		"engine": "/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"
	})"));
	const FString Before = FReplyText::Write(Listing);
	TSharedPtr<FJsonObject> Result = Listing;
	FString Message = Reply.Fill(TEXT("Read {A}/SM_A.SM_A and {B}/SM_B.SM_B."));
	TestTrue(TEXT("a reply naming another team's content is confined"),
		McpReplyScope::Confine(Fixture.A, TEXT("reply-scope-listing"), Message, Result));
	const FString After = FReplyText::Write(Result);

	TestFalse(TEXT("no path of Team B's is left anywhere in the reply"), After.Contains(Fixture.TeamB) || Message.Contains(Fixture.TeamB));
	TestFalse(TEXT("nor anything said of Team B's actor in its entry"), After.Contains(TEXT("\"B1\"")) || After.Contains(TEXT("\"B2\"")));
	TestEqual(TEXT("prose keeps its own path and replaces the other"), Message, Reply.Fill(TEXT("Read {A}/SM_A.SM_A and ")) + Shown + TEXT("."));
	const TArray<TSharedPtr<FJsonValue>>& Assets = Result->GetArrayField(TEXT("assets"));
	TestEqual(TEXT("a listing keeps its own, the engine's and the folders above its own, and drops Team B's"), Assets.Num(), 4);
	const TArray<TSharedPtr<FJsonValue>>& Actors = Result->GetArrayField(TEXT("actors"));
	TArray<FString> Names;
	for (const TSharedPtr<FJsonValue>& Actor : Actors)
	{
		Names.Add(Actor->AsObject()->GetStringField(TEXT("name")));
	}
	TestEqual(TEXT("entries that are Team B's go whole, its own stay whatever they refer to (an actor's own file by its map), "
		"and one that says not what it is goes on any path of Team B's"), FString::Join(Names, TEXT(",")), FString(TEXT("A1,A2,A3,A4,A5")));
	TestEqual(TEXT("an entry of its own keeps only its own references in a list"),
		Actors[2]->AsObject()->GetArrayField(TEXT("references")).Num(), 1);
	TestEqual(TEXT("and has a reference of Team B's replaced"), Actors[1]->AsObject()->GetStringField(TEXT("class")), Shown);
	TestEqual(TEXT("as one outside both teams' paths"), Actors[4]->AsObject()->GetStringField(TEXT("class")), Shown);
	TestFalse(TEXT("which is named nowhere"), After.Contains(Fixture.Root + TEXT("/Shared")));
	TestFalse(TEXT("a field keyed by Team B's content goes"), Result->GetObjectField(TEXT("byPath"))->HasField(Fixture.TeamB + TEXT("/SM_B")));
	TestTrue(TEXT("one keyed by its own stays"), Result->GetObjectField(TEXT("byPath"))->HasField(Fixture.TeamA + TEXT("/SM_A")));
	TestEqual(TEXT("a lone path of Team B's is replaced"), Result->GetStringField(TEXT("worldName")), Shown);
	TestEqual(TEXT("and inside export text"), Result->GetStringField(TEXT("parent")), TEXT("Material'") + Shown + TEXT("'"));
	TestEqual(TEXT("a path that climbs out of its folder is not trusted"), Result->GetStringField(TEXT("climb")), Shown);
	TestTrue(TEXT("the engine's content is left"), Result->GetStringField(TEXT("engine")).StartsWith(TEXT("/Engine/")));
	TestTrue(TEXT("the reply says it lost something"), After.Contains(TEXT("held to the paths this caller may use")));
	TestEqual(TEXT("the handler's own object is not changed"), FReplyText::Write(Listing), Before);

	// A reply of its own content only goes as it was, the same object.
	const TSharedPtr<FJsonObject> Own = Reply.Json(TEXT(R"({"assets": ["{A}/SM_A", "/Engine/BasicShapes/Cube"], "folder": "{R}"})"));
	TSharedPtr<FJsonObject> Same = Own;
	FString Plain = Reply.Fill(TEXT("Listed {A}."));
	TestFalse(TEXT("a reply inside the caller's paths is not touched"), McpReplyScope::Confine(Fixture.A, TEXT("reply-scope-own"), Plain, Same));
	TestTrue(TEXT("it is the handler's object"), Same == Own);

	// What the request named itself is said back to it (a refusal naming what it refused); what it did not name is not,
	// nor a relative name outside its paths, typed as a search or under any key: rooted as a handler roots it, it is no
	// name the caller may reach, so a listing of what matched it stays confined.
	const TSharedPtr<FJsonObject> Asked = Reply.Json(TEXT(R"({"assetPath": "{B}/SM_Asked", "query": "TeamB_Other/SM_Typed"})"));
	{
		const McpCapabilityPrincipal::FActiveRequestScope Caller(&Fixture.A); // as the dispatch remembers it
		McpReplyScope::Remember(TEXT("reply-scope-named"), Asked);
	}
	FString Refusal = Reply.Fill(TEXT("{B}/SM_Asked and /Game/TeamB_Other/SM_Typed are not found; {B}/SM_Near is."));
	TSharedPtr<FJsonObject> None;
	McpReplyScope::Confine(Fixture.A, TEXT("reply-scope-named"), Refusal, None);
	TestEqual(TEXT("a refusal names what the caller named, and nothing else of Team B's"), Refusal,
		Reply.Fill(TEXT("{B}/SM_Asked and ")) + Shown + TEXT(" are not found; ") + Shown + TEXT(" is."));
	McpReplyScope::Forget(TEXT("reply-scope-named")); // its reply has gone
	FString Again = Reply.Fill(TEXT("{B}/SM_Asked"));
	McpReplyScope::Confine(Fixture.A, TEXT("reply-scope-named"), Again, None);
	TestEqual(TEXT("and only in that request's own reply"), Again, Shown);

	// A caller held to one map: the play-in-editor copy of that map is that map, another map is not.
	FMcpCapabilityPrincipal MapOnly = Fixture.A;
	MapOnly.AllowedPathPrefixes = {Fixture.TeamA + TEXT("/Maps/L_A")};
	FString Played = Reply.Fill(TEXT("{A}/Maps/UEDPIE_0_L_A.L_A:PersistentLevel.Hero in {A}/Maps/L_Other"));
	McpReplyScope::Confine(MapOnly, TEXT("reply-scope-pie"), Played, None);
	TestEqual(TEXT("a play-in-editor copy answers to the map it was made from"), Played,
		Reply.Fill(TEXT("{A}/Maps/UEDPIE_0_L_A.L_A:PersistentLevel.Hero in ")) + Shown);
	return true;
}
#endif
