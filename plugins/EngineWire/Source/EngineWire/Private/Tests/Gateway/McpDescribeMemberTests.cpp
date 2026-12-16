// McpDescribeMemberTests.cpp — a describe by a folded family's member action answers that member alone
// (Gateway/Describe/McpNativeGatewayDescribeMember.h), and changes nothing the record holds.

#include "MCP/Gateway/Describe/McpNativeGatewayDescribeMember.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewaySearchMatch.h"
#include "MCP/Gateway/Search/McpSearchMember.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

#include <initializer_list>

namespace
{
TSharedPtr<FJsonObject> MemberTestProperty(const TCHAR* Description)
{
	TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("type"), TEXT("string"));
	Body->SetStringField(TEXT("description"), Description);
	return Body;
}

TSharedPtr<FJsonObject> MemberTestParameter(const TCHAR* Name, const TCHAR* Description)
{
	TSharedPtr<FJsonObject> View = MakeShared<FJsonObject>();
	View->SetStringField(TEXT("name"), Name);
	View->SetStringField(TEXT("description"), Description);
	return View;
}

TArray<TSharedPtr<FJsonValue>> MemberTestLines(std::initializer_list<const TCHAR*> Texts)
{
	TArray<TSharedPtr<FJsonValue>> Out;
	for (const TCHAR* Text : Texts) Out.Add(MakeShared<FJsonValueString>(Text));
	return Out;
}

// An example that names its member by Field: the selector, or the member's own action.
TSharedPtr<FJsonValue> MemberTestExample(const TCHAR* Field, const TCHAR* Named)
{
	TSharedPtr<FJsonObject> Input = MakeShared<FJsonObject>();
	Input->SetStringField(Field, Named);
	TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetObjectField(TEXT("input"), Input);
	return MakeShared<FJsonValueObject>(Body);
}

TArray<FString> MemberTestNames(const TSharedPtr<FJsonObject>& Contract)
{
	TArray<FString> Out;
	for (const TSharedPtr<FJsonValue>& Each : Contract->GetArrayField(TEXT("parameters"))) Out.Add(Each->AsObject()->GetStringField(TEXT("name")));
	return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpDescribeMemberTest,
	"EngineWire.Gateway.DescribeMember",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDescribeMemberTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TCHAR* const Kinds = TEXT("Which variant to run; omit for 'duration'.\nduration: Set how long it lasts.\nstacking: Set how it stacks.");
	FMcpCapabilityRecord Record;
	Record.Id = TEXT("member_test.configure_effect");
	Record.Parent = TEXT("member_test");
	Record.DispatchBySelector = TEXT("setting");
	Record.DispatchByActions.Add(TEXT("duration"), TEXT("set_effect_duration"));
	Record.DispatchByActions.Add(TEXT("stacking"), TEXT("set_effect_stacking"));
	Record.DispatchByDeclaredBy.Add(TEXT("period"), TArray<FString>{TEXT("duration")});
	Record.DispatchByDeclaredBy.Add(TEXT("stackLimitCount"), TArray<FString>{TEXT("stacking")});
	TSharedPtr<FJsonObject> StackingNeeds = MakeShared<FJsonObject>();
	StackingNeeds->SetArrayField(TEXT("required"), MemberTestLines({TEXT("stackLimitCount")}));
	Record.DispatchByRequires = MakeShared<FJsonObject>();
	Record.DispatchByRequires->SetObjectField(TEXT("set_effect_stacking"), StackingNeeds);
	TSharedPtr<FJsonObject> DurationNeeds = MakeShared<FJsonObject>();
	DurationNeeds->SetArrayField(TEXT("oneOf"), MemberTestLines({TEXT("period"), TEXT("effectPath")}));
	Record.DispatchByRequires->SetObjectField(TEXT("set_effect_duration"), DurationNeeds);
	// An old name folded into the family: a call by it runs the member it pins.
	FMcpLegacyPair Old;
	Old.Action = TEXT("tick_effect");
	Old.FoldedPins = MakeShared<FJsonObject>();
	Old.FoldedPins->SetStringField(TEXT("setting"), TEXT("duration"));
	Record.LegacyPairs.Add(Old);
	// What each member answers with: one field every member declares, one that is the duration's alone.
	Record.OutputSchema = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> Outputs = MakeShared<FJsonObject>();
	Outputs->SetObjectField(TEXT("blueprintPath"), MemberTestProperty(TEXT("The effect written.")));
	Outputs->SetObjectField(TEXT("periodApplied"), MemberTestProperty(TEXT("Whether it ticks.")));
	Record.OutputSchema->SetObjectField(TEXT("properties"), Outputs);
	Record.DispatchByOutputsBy.Add(TEXT("periodApplied"), TArray<FString>{TEXT("duration")});
	// Each member's own example, as its record wrote it.
	Record.DispatchByExamples = MakeShared<FJsonObject>();
	for (const TCHAR* Kind : {TEXT("duration"), TEXT("stacking")})
	{
		TSharedPtr<FJsonObject> Written = MakeShared<FJsonObject>();
		Written->SetStringField(TEXT("effectPath"), TEXT("/Game/GE_Own"));
		Written->SetStringField(TEXT("setting"), Kind);
		Record.DispatchByExamples->SetObjectField(Kind, Written);
	}
	Record.InputSchema = MakeShared<FJsonObject>();
	const TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
	Properties->SetObjectField(TEXT("effectPath"), MemberTestProperty(TEXT("The effect.")));
	Properties->SetObjectField(TEXT("period"), MemberTestProperty(TEXT("Seconds between executions.")));
	Properties->SetObjectField(TEXT("stackLimitCount"), MemberTestProperty(TEXT("Most stacks.")));
	Properties->SetObjectField(TEXT("setting"), MemberTestProperty(Kinds));
	Properties->GetObjectField(TEXT("setting"))->SetArrayField(TEXT("enum"), MemberTestLines({TEXT("duration"), TEXT("stacking")}));
	Properties->GetObjectField(TEXT("setting"))->SetStringField(TEXT("default"), TEXT("duration"));   // a call with no setting runs duration
	Record.InputSchema->SetObjectField(TEXT("properties"), Properties);
	Record.InputSchema->SetArrayField(TEXT("requiredOneOf"), MemberTestLines({TEXT("period"), TEXT("stackLimitCount")}));

	TestEqual(TEXT("a member's action names its selector value"), McpDescribedMember(Record, TEXT("set_effect_stacking")), FString(TEXT("stacking")));
	TestTrue(TEXT("an action that is no member names none"), McpDescribedMember(Record, TEXT("set_effect_tags")).IsEmpty());
	FMcpCapabilityRecord Plain;
	Plain.Id = TEXT("member_test.plain");
	TestTrue(TEXT("a record that is no family has no members"), McpDescribedMember(Plain, TEXT("plain")).IsEmpty());

	// The contract as describe makes it: views of its own, the schema and the examples the record's.
	const auto Whole = [&Record, Kinds]()
	{
		TSharedPtr<FJsonObject> Contract = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Views;
		Views.Add(MakeShared<FJsonValueObject>(MemberTestParameter(TEXT("effectPath"), TEXT("The effect."))));
		Views.Add(MakeShared<FJsonValueObject>(MemberTestParameter(TEXT("period"), TEXT("Seconds between executions."))));
		Views.Add(MakeShared<FJsonValueObject>(MemberTestParameter(TEXT("setting"), Kinds)));
		Views.Add(MakeShared<FJsonValueObject>(MemberTestParameter(TEXT("stackLimitCount"), TEXT("Most stacks."))));
		Views[2]->AsObject()->SetArrayField(TEXT("enum"), MemberTestLines({TEXT("duration"), TEXT("stacking")}));
		Views[3]->AsObject()->SetArrayField(TEXT("variants"), MemberTestLines({TEXT("stacking")}));
		Contract->SetArrayField(TEXT("parameters"), Views);
		Contract->SetObjectField(TEXT("inputSchema"), Record.InputSchema);
		Contract->SetObjectField(TEXT("outputSchema"), Record.OutputSchema);
		TArray<TSharedPtr<FJsonValue>> Examples;
		Examples.Add(MemberTestExample(TEXT("setting"), TEXT("duration")));
		Examples.Add(MemberTestExample(TEXT("action"), TEXT("set_effect_duration")));
		Examples.Add(MemberTestExample(TEXT("action"), TEXT("set_effect_stacking")));
		Examples.Add(MemberTestExample(TEXT("effectPath"), TEXT("/Game/GE_Any")));
		// By the family's own action (the default member's call), by a folded old name, and one that names no member
		// but sends what only duration reads.
		Examples.Add(MemberTestExample(TEXT("action"), TEXT("configure_effect")));
		Examples.Add(MemberTestExample(TEXT("action"), TEXT("tick_effect")));
		Examples.Add(MemberTestExample(TEXT("period"), TEXT("1")));
		Contract->SetArrayField(TEXT("legacyIds"), MemberTestLines({TEXT("set_effect_duration"), TEXT("set_effect_stacking")}));
		Contract->SetArrayField(TEXT("examples"), Examples);
		Contract->SetArrayField(TEXT("whenToUse"), MemberTestLines({TEXT("setting=duration: It must end."), TEXT("setting=stacking|duration: It must build up."), TEXT("An effect must change.")}));
		Contract->SetArrayField(TEXT("whenNotToUse"), MemberTestLines({TEXT("setting=duration: It is instant.")}));
		TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
		Next->SetStringField(TEXT("operation"), TEXT("execute"));
		Next->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
		Contract->SetObjectField(TEXT("nextCall"), Next);
		return Contract;
	};

	const TSharedPtr<FJsonObject> Member = Whole();
	McpScopeContractToMember(Member, Record, TEXT("stacking"));
	TestEqual(TEXT("the shared parameters, the selector and the member's own"), MemberTestNames(Member),
		TArray<FString>{TEXT("effectPath"), TEXT("setting"), TEXT("stackLimitCount")});
	const TSharedPtr<FJsonObject> SettingView = Member->GetArrayField(TEXT("parameters"))[1]->AsObject();
	const TSharedPtr<FJsonObject> LimitView = Member->GetArrayField(TEXT("parameters"))[2]->AsObject();
	TestTrue(TEXT("what the member requires reads required, with no list of the members that read it"), LimitView->GetBoolField(TEXT("required")) && !LimitView->HasField(TEXT("variants")));
	TestEqual(TEXT("the selector takes this member alone"), SettingView->GetArrayField(TEXT("enum")).Num(), 1);
	const TSharedPtr<FJsonObject> Scoped = Member->GetObjectField(TEXT("inputSchema"));
	TestEqual(TEXT("the schema requires what the member does, and the selector: left out, the default member would run"), Scoped->GetArrayField(TEXT("required")).Num(), 2);
	const TSharedPtr<FJsonObject> Schema = Scoped->GetObjectField(TEXT("properties"));
	TestTrue(TEXT("so the selector reads required and offers no default"), SettingView->GetBoolField(TEXT("required")) && !Schema->GetObjectField(TEXT("setting"))->HasField(TEXT("default")));
	const TArray<TSharedPtr<FJsonValue>>& Either = Scoped->GetArrayField(TEXT("requiredOneOf"));
	TestTrue(TEXT("the family's one-of names only what this member reads"), Either.Num() == 1 && Either[0]->AsString() == TEXT("stackLimitCount"));
	TestTrue(TEXT("the schema holds the same ones"), Schema->HasField(TEXT("stackLimitCount")) && Schema->HasField(TEXT("effectPath")) && !Schema->HasField(TEXT("period")));
	TestEqual(TEXT("the selector says its own line"), Schema->GetObjectField(TEXT("setting"))->GetStringField(TEXT("description")),
		FString(TEXT("Which variant to run.\nstacking: Set how it stacks.")));
	const TArray<TSharedPtr<FJsonValue>>& Shown = Member->GetArrayField(TEXT("examples"));
	TestEqual(TEXT("its record's own example, the one under its old action and the one that names no member; none of duration's"), Shown.Num(), 3);
	for (const TSharedPtr<FJsonValue>& Each : Shown)
	{
		const TSharedPtr<FJsonObject> Sent = Each->AsObject()->GetObjectField(TEXT("input"));
		TestTrue(TEXT("each example is the call the contract sends: the member pinned, no action, nothing it does not read"),
			Sent->GetStringField(TEXT("setting")) == TEXT("stacking") && !Sent->HasField(TEXT("action")) && !Sent->HasField(TEXT("period")));
	}
	TestEqual(TEXT("its record's own example comes first"), Shown[0]->AsObject()->GetObjectField(TEXT("input"))->GetStringField(TEXT("effectPath")), FString(TEXT("/Game/GE_Own")));
	const TSharedPtr<FJsonObject> Timed = Whole();
	McpScopeContractToMember(Timed, Record, TEXT("duration"));
	// Its own, its bare call once (four of the family's examples are that call), the one naming no member, its period.
	TestEqual(TEXT("one example a call, with the default member's and the folded old name's"), Timed->GetArrayField(TEXT("examples")).Num(), 4);
	const TSharedPtr<FJsonObject> TimedSchema = Timed->GetObjectField(TEXT("inputSchema"));
	TestTrue(TEXT("the default member keeps the default and may still leave the selector out"), !TimedSchema->HasField(TEXT("required")) &&
		TimedSchema->GetObjectField(TEXT("properties"))->GetObjectField(TEXT("setting"))->GetStringField(TEXT("description")).Contains(TEXT("omit for")));
	TestEqual(TEXT("a member's own one-of replaces the family's"), TimedSchema->GetArrayField(TEXT("requiredOneOf")).Num(), 2);
	TestFalse(TEXT("the other members' old names stay with the family"), Member->HasField(TEXT("legacyIds")));
	const TSharedPtr<FJsonObject> Answered = Member->GetObjectField(TEXT("outputSchema"))->GetObjectField(TEXT("properties"));
	TestTrue(TEXT("it lists what it answers with, not another member's output"), Answered->HasField(TEXT("blueprintPath")) && !Answered->HasField(TEXT("periodApplied")));
	TestEqual(TEXT("and the record's output schema still holds both"), Outputs->Values.Num(), 2);
	const TArray<TSharedPtr<FJsonValue>>& Use = Member->GetArrayField(TEXT("whenToUse"));
	TestTrue(TEXT("its own lines without their marks, and the family's"), Use.Num() == 2 && Use[0]->AsString() == TEXT("It must build up.") && Use[1]->AsString() == TEXT("An effect must change."));
	TestEqual(TEXT("no line of another member"), Member->GetArrayField(TEXT("whenNotToUse")).Num(), 0);
	TestEqual(TEXT("the execute call pins the member"), Member->GetObjectField(TEXT("nextCall"))->GetObjectField(TEXT("params"))->GetStringField(TEXT("setting")), FString(TEXT("stacking")));
	const TSharedPtr<FJsonObject> Block = Member->GetObjectField(TEXT("member"));
	TestTrue(TEXT("it says what was left out and where the family is"), Block->GetStringField(TEXT("value")) == TEXT("stacking") &&
		Block->GetNumberField(TEXT("parametersOfOthers")) == 1 && Block->GetObjectField(TEXT("wholeFamily"))->GetStringField(TEXT("capability")) == Record.Id);
	const TArray<TSharedPtr<FJsonValue>>& Siblings = Block->GetArrayField(TEXT("otherMembers"));
	TestTrue(TEXT("and names the other members by the action a describe of each takes"), Siblings.Num() == 1 && Siblings[0]->AsString() == TEXT("set_effect_duration"));

	// The record is as it was: the next describe of the family lists everything.
	TestTrue(TEXT("the record's schema still holds every parameter"), Properties->HasField(TEXT("period")) && Properties->Values.Num() == 4);
	TestEqual(TEXT("and the selector's whole description"), Properties->GetObjectField(TEXT("setting"))->GetStringField(TEXT("description")), FString(Kinds));
	TestEqual(TEXT("a fresh contract of the family is whole"), MemberTestNames(Whole()).Num(), 4);

	TestEqual(TEXT("and the selector's every value"), Properties->GetObjectField(TEXT("setting"))->GetArrayField(TEXT("enum")).Num(), 2);

	// search: the first row's signature is the named member's, with its own example.
	const TSharedPtr<FJsonObject> Signed = McpSearchSignature(Record, TEXT("stacking"));
	TestTrue(TEXT("the signature takes the member's value alone and requires what the member does"),
		Signed->GetObjectField(TEXT("selector"))->GetArrayField(TEXT("values")).Num() == 1 &&
		Signed->GetObjectField(TEXT("required"))->HasField(TEXT("stackLimitCount")) && !Signed->HasField(TEXT("variantRequired")));
	TestEqual(TEXT("with the member's own example"), Signed->GetObjectField(TEXT("example"))->GetStringField(TEXT("effectPath")), FString(TEXT("/Game/GE_Own")));
	TestTrue(TEXT("and the family's one-of without what the member does not read"), Signed->GetArrayField(TEXT("oneOf")).Num() == 1 &&
		McpSearchSignature(Record, TEXT("duration"))->GetArrayField(TEXT("oneOf")).Num() == 2);
	TestEqual(TEXT("a family with no member named keeps every value"), McpSearchSignature(Record)->GetObjectField(TEXT("selector"))->GetArrayField(TEXT("values")).Num(), 2);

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
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
