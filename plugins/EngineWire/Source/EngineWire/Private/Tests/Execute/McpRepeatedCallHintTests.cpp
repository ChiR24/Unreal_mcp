// McpRepeatedCallHintTests.cpp — the third call in a row that changes one item says which list takes them all
// (MCP/Execute/Guidance/McpRepeatedCallHint.h), on the shipped catalogue: once a run, never on a poll, and never a list
// that means something else.

#include "MCP/Execute/Guidance/McpRepeatedCallHint.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
constexpr int32 HintsAfter = 3;

TSharedPtr<FJsonObject> Parse(const FString& Json)
{
	TSharedPtr<FJsonObject> Out;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Out);
	return Out;
}

// The hint each of Calls (params as JSON) gets, sent one after the other by one caller; a leading '!' marks one that failed.
TArray<FString> Hints(const TCHAR* Capability, const TArray<FString>& Calls)
{
	const FString Caller = TEXT("hint-test-") + FGuid::NewGuid().ToString();
	TArray<FString> Out;
	for (const FString& Call : Calls)
	{
		const bool bFailed = Call.StartsWith(TEXT("!"));
		const TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
		McpRepeatedCallHint::Add(Caller, Capability, Parse(bFailed ? Call.RightChop(1) : Call), !bFailed, Receipt);
		FString Hint;
		Receipt->TryGetStringField(TEXT("hint"), Hint);
		Out.Add(Hint);
	}
	return Out;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRepeatedCallHintTest, "EngineWire.Execute.RepeatedCallHint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRepeatedCallHintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TCHAR* Finder = TEXT("blueprint.inspect_graph");
	const FString A = TEXT(R"({"info":"functions","words":"game time"})");
	const FString B = TEXT(R"({"info":"functions","words":"jump","memberClass":"Character"})");
	const FString C = TEXT(R"({"info":"functions","words":"distance"})");
	const FString D = TEXT(R"({"info":"functions","words":"launch"})");
	TArray<FString> Said = Hints(Finder, {A, B, C, D});
	TestTrue(TEXT("two calls are no run"), Said[0].IsEmpty() && Said[1].IsEmpty());
	TestTrue(*FString::Printf(TEXT("the third names the list that takes them all (%s)"), *Said[2]),
		Said[2].Contains(TEXT("searches takes a list of {memberClass, words}")) || Said[2].Contains(TEXT("searches takes a list of {words, memberClass}")));
	TestTrue(TEXT("and says so once a run"), Said[3].IsEmpty());

	TestTrue(TEXT("another limit, and a parameter the variant does not read (offset), are no reason to say nothing"),
		Hints(Finder, {TEXT(R"({"info":"functions","words":"a b","limit":5})"), TEXT(R"({"info":"functions","words":"c d","limit":10,"offset":3})"),
			TEXT(R"({"info":"functions","words":"e f"})")}).Last().Contains(TEXT("searches takes a list of {words}")));
	TestTrue(TEXT("a poll is no run"), Hints(Finder, {A, A, A, A}).Last().IsEmpty());
	TestFalse(TEXT("a failure neither counts nor ends the run"), Hints(Finder, {A, TEXT("!") + B, C, D}).Last().IsEmpty());
	TestTrue(TEXT("another variant of the family starts over"),
		Hints(Finder, {A, C, TEXT(R"({"info":"node_types","filter":"IK"})")}).Last().IsEmpty());

	Said = Hints(TEXT("blueprint.inspect_graph"), {TEXT(R"({"info":"node","blueprintPath":"/Game/BP","nodeId":"1"})"),
		TEXT(R"({"info":"node","blueprintPath":"/Game/BP","nodeId":"2"})"), TEXT(R"({"info":"node","blueprintPath":"/Game/BP","nodeId":"3"})")});
	TestTrue(*FString::Printf(TEXT("a varied name whose plural takes a list (%s)"), *Said[2]), Said[2].Contains(TEXT("nodeIds takes a list")));

	Said = Hints(TEXT("control_actor.set_transform"), {TEXT(R"({"actorName":"Lamp_1","location":[0,0,0]})"),
		TEXT(R"({"actorName":"Lamp_2","location":[100,0,0]})"), TEXT(R"({"actorName":"Lamp_3","location":[200,0,0]})")});
	TestTrue(*FString::Printf(TEXT("a list whose items hold every varied name (%s)"), *Said[2]),
		Said[2].Contains(TEXT("each for one item: actors takes a list of {actorName, location}, so the rest can be one call.")));

	Said = Hints(TEXT("blueprint.edit_graph"), {TEXT(R"({"edit":"batch","blueprintPath":"/Game/BP","operations":[{"action":"a"}]})"),
		TEXT(R"({"edit":"batch","blueprintPath":"/Game/BP","operations":[{"action":"b"}]})"), TEXT(R"({"edit":"batch","blueprintPath":"/Game/BP","operations":[{"action":"c"}]})")});
	TestTrue(TEXT("a call that already sends a list is left alone"), Said[2].IsEmpty());

	// A list that merely shares a name with what changed is not named, and a run no list takes gets no hint. Each case is
	// sent three times, # counting up.
	const TPair<const TCHAR*, const TCHAR*> Silent[] = {
		{TEXT("animation_physics.compile_rig_profile"), TEXT(R"({"skeletalMeshPath":"/Game/SK","tolerance":#})")}, // tolerances: one a LOD
		{TEXT("control_actor.get_transform"), TEXT(R"({"readMode":"motion","actorName":"Guard_#"})")}, // watch: others beside the one
		{TEXT("build_environment.create_spline"), TEXT(R"({"kind":"actor","location":[#,0,0]})")}, // points have a location each
		{TEXT("blueprint.arrange_widgets"), TEXT(R"({"widgetPath":"/Game/WBP","resolution":"#0x1080"})")}, // resolutions: checked after
		{TEXT("blueprint.create_widget_template"), TEXT(R"({"screen":"main_menu","name":"WBP_#","title":"Game #"})")}, // entries: credits
		{TEXT("control_actor.set_transform"), TEXT(R"({"actorName":"Lamp_1","location":[#,0,0]})")}, // one actor, moved again
		{TEXT("build_environment.edit_landscape"), TEXT(R"({"landscapeName":"Land","layerName":"Layer_#"})")}};
	for (const TPair<const TCHAR*, const TCHAR*>& Case : Silent)
	{
		TArray<FString> Calls;
		for (int32 At = 1; At <= HintsAfter; ++At) Calls.Add(FString(Case.Value).Replace(TEXT("#"), *FString::FromInt(At)));
		const FString Last = Hints(Case.Key, Calls).Last();
		TestTrue(*FString::Printf(TEXT("%s has no list for this (%s)"), Case.Key, *Last), Last.IsEmpty());
	}

	// Callers do not share a run, and only so many are remembered: one long idle starts over.
	const TSharedPtr<FJsonObject> Receipt = MakeShared<FJsonObject>();
	for (int32 At = 0; At < 200; ++At) McpRepeatedCallHint::Add(FString::Printf(TEXT("hint-test-crowd-%d"), At), Finder, Parse(At % 2 ? A : C), true, Receipt);
	TestFalse(TEXT("two hundred callers with one call each are no run"), Receipt->HasField(TEXT("hint")));

	// Over the whole catalogue: no list is offered that the family's running variant does not read, the default one's when
	// the call leaves its selector out.
	int32 Offered = 0;
	for (const FMcpCapabilityRecord& Record : FMcpCapabilityStore::Get().GetRecords())
	{
		const TSharedPtr<FJsonObject>* Properties = nullptr;
		if (!Record.InputSchema.IsValid() || !Record.InputSchema->TryGetObjectField(TEXT("properties"), Properties)) continue;
		TArray<FString> Members;
		Record.DispatchByActions.GetKeys(Members);
		Members.Add(FString());
		FString Default;
		const TSharedPtr<FJsonObject>* Selector = nullptr;
		if ((*Properties)->TryGetObjectField(Record.DispatchBySelector, Selector)) (*Selector)->TryGetStringField(TEXT("default"), Default);
		for (const FString& Member : Members)
		{
			for (const auto& Field : (*Properties)->Values)
			{
				const FString Name(Field.Key.Len(), *Field.Key);
				TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
				if (!Member.IsEmpty()) Params->SetStringField(Record.DispatchBySelector, Member);
				Params->SetStringField(Name, TEXT("x"));
				const FString Form = McpRepeatedCallHint::FasterForm(Record, {Name}, Params);
				FString List, Rest;
				if (!Form.Split(TEXT(" takes a list"), &List, &Rest)) continue;
				++Offered;
				const TArray<FString>* ReadBy = Record.DispatchByDeclaredBy.Find(List);
				const FString Runs = Member.IsEmpty() ? Default : Member;
				if (ReadBy && !Runs.IsEmpty() && !ReadBy->Contains(Runs))
				{
					AddError(FString::Printf(TEXT("%s %s: %s is not read by that variant"), *Record.Id, *Member, *List));
				}
			}
		}
	}
	TestTrue(*FString::Printf(TEXT("the catalogue offers lists (%d)"), Offered), Offered >= 40);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
