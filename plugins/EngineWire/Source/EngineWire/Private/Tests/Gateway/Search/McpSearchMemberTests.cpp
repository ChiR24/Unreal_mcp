// McpSearchMemberTests.cpp — search names the one member of a folded family a request asks for
// (Gateway/Search/McpSearchMember.h), so the family's row describes that member next.

#include "MCP/Gateway/Search/McpSearchMember.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace
{
// The request's content words as search makes them (lower-cased, inflections and synonyms folded).
TArray<FString> MemberTestAsked(const TCHAR* Request)
{
	TArray<FString> All;
	McpSearchWords(Request, All);
	TArray<FString> Words;
	McpSearchContentWords(All, Words);
	return Words;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpSearchMemberTest,
	"EngineWire.Gateway.SearchMember",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSearchMemberTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FMcpCapabilityRecord Record;
	Record.Id = TEXT("member_test.configure_effect");
	Record.Parent = TEXT("member_test");
	Record.DispatchBySelector = TEXT("setting");
	Record.DispatchByActions.Add(TEXT("duration"), TEXT("set_effect_duration"));
	Record.DispatchByActions.Add(TEXT("stacking"), TEXT("set_effect_stacking"));

	// search: the family's row describes a member next only when the request names that one member.
	// The request's content words as search makes them (lower-cased, inflections and synonyms folded).
	const auto NextOf = [&Record](const TCHAR* Request)
	{
		TArray<FString> All;
		McpSearchWords(Request, All);
		TArray<FString> Words;
		McpSearchContentWords(All, Words);
		TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
		Next->SetStringField(TEXT("operation"), TEXT("describe"));
		Next->SetStringField(TEXT("capability"), Record.Id);
		FJsonObject Row;
		Row.SetObjectField(TEXT("nextCall"), Next);
		McpPointRowAtMember(Row, Record, McpRequestedMember(Record, Words));
		return Next;
	};
	const TSharedPtr<FJsonObject> Named = NextOf(TEXT("effect stacking"));
	TestTrue(TEXT("a request that names one member describes it by its action"), Named->GetStringField(TEXT("action")) == TEXT("set_effect_stacking") &&
		Named->GetStringField(TEXT("tool")) == Record.Parent && !Named->HasField(TEXT("capability")));
	TestTrue(TEXT("a word of the family's own name names no member"), NextOf(TEXT("effect"))->HasField(TEXT("capability")));
	TestTrue(TEXT("a request that names none keeps the family"), NextOf(TEXT("spawn actor"))->HasField(TEXT("capability")));
	FMcpCapabilityRecord Verbs;
	Verbs.Id = TEXT("member_test.edit_thing");
	Verbs.Parent = TEXT("member_test");
	Verbs.DispatchBySelector = TEXT("edit");
	Verbs.DispatchByActions.Add(TEXT("add"), TEXT("add_thing"));
	Verbs.DispatchByActions.Add(TEXT("rename"), TEXT("rename_part"));
	TArray<FString> VerbAlone;
	McpSearchWords(TEXT("add"), VerbAlone);
	TSharedPtr<FJsonObject> Kept = MakeShared<FJsonObject>();
	Kept->SetStringField(TEXT("operation"), TEXT("describe"));
	Kept->SetStringField(TEXT("capability"), Verbs.Id);
	FJsonObject VerbRow;
	VerbRow.SetObjectField(TEXT("nextCall"), Kept);
	McpPointRowAtMember(VerbRow, Verbs, McpRequestedMember(Verbs, VerbAlone));
	TestTrue(TEXT("a member's verb alone names no member"), Kept->HasField(TEXT("capability")));
	TArray<FString> VerbAndThing;
	McpSearchWords(TEXT("add thing"), VerbAndThing);
	TestEqual(TEXT("a verb names its member when the request names the family's thing too"), McpRequestedMember(Verbs, VerbAndThing), FString(TEXT("add")));
	Verbs.DispatchByActions.Add(TEXT("long"), TEXT("add_long_part"));
	TArray<FString> Half;
	McpSearchWords(TEXT("long"), Half);
	TArray<FString> Both;
	McpSearchWords(TEXT("long part"), Both);
	TestTrue(TEXT("half of a member's own words names no member"), McpRequestedMember(Verbs, Half).IsEmpty());
	TestEqual(TEXT("all of them name it, over a member that holds fewer"), McpRequestedMember(Verbs, Both), FString(TEXT("long")));
	// A word two members hold names one of them only with its verb.
	FMcpCapabilityRecord Mesh;
	Mesh.Id = TEXT("member_test.edit_mesh");
	Mesh.Parent = TEXT("member_test");
	Mesh.DispatchBySelector = TEXT("edit");
	Mesh.DispatchByActions.Add(TEXT("append_vertex"), TEXT("append_vertex"));
	Mesh.DispatchByActions.Add(TEXT("set_vertex_position"), TEXT("set_vertex_position"));
	TArray<FString> Move;
	McpSearchWords(TEXT("move a vertex"), Move);
	TArray<FString> Append;
	McpSearchWords(TEXT("append vertex"), Append);
	TestTrue(TEXT("a word two members hold names neither without a verb"), McpRequestedMember(Mesh, Move).IsEmpty());
	TestEqual(TEXT("with its verb it names that member"), McpRequestedMember(Mesh, Append), FString(TEXT("append_vertex")));
	Verbs.DispatchByActions.Add(TEXT("again"), TEXT("thing_add"));
	TestTrue(TEXT("two members that hold the same words name none"), McpRequestedMember(Verbs, VerbAndThing).IsEmpty());

	// An action's function words are not asked for: content words hold none.
	FMcpCapabilityRecord Find;
	Find.Id = TEXT("member_test.find");
	Find.DispatchBySelector = TEXT("findBy");
	Find.DispatchByActions.Add(TEXT("name"), TEXT("find_by_name"));
	Find.DispatchByActions.Add(TEXT("tag"), TEXT("find_by_tag"));
	TestEqual(TEXT("a member whose action holds a function word is named without it"), McpRequestedMember(Find, MemberTestAsked(TEXT("find things by tag"))), FString(TEXT("tag")));

	// A one-word action is its own verb; a word the request gives for another member rules this one out.
	FMcpCapabilityRecord Model;
	Model.Id = TEXT("member_test.model_mesh");
	Model.DispatchBySelector = TEXT("op");
	Model.DispatchByActions.Add(TEXT("extrude"), TEXT("extrude"));
	Model.DispatchByActions.Add(TEXT("offset"), TEXT("offset_faces"));
	const TArray<FString> TopFace = MemberTestAsked(TEXT("extrude the top face"));
	TestEqual(TEXT("a one-word action is named by its word, over a member that holds only the object"), McpRequestedMember(Model, TopFace), FString(TEXT("extrude")));
	const TSet<FString> Common = {TEXT("extrude")};
	TestEqual(TEXT("unless half the catalog holds that word: it then names nothing and rules nothing out"), McpRequestedMember(Model, TopFace, &Common), FString(TEXT("offset")));
	FMcpCapabilityRecord Editor;
	Editor.Id = TEXT("member_test.configure_editor");
	Editor.DispatchBySelector = TEXT("part");
	Editor.DispatchByActions.Add(TEXT("close_tab"), TEXT("close_tab"));
	Editor.DispatchByActions.Add(TEXT("window"), TEXT("restore_editor_window"));
	TestTrue(TEXT("a request that asks for another member by its first word names neither"), McpRequestedMember(Editor, MemberTestAsked(TEXT("close a floating editor window"))).IsEmpty());
	TestEqual(TEXT("without that word the member is named"), McpRequestedMember(Editor, MemberTestAsked(TEXT("floating editor window"))), FString(TEXT("window")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
