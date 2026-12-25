// McpExecuteSelectTests.cpp — options.select / omit keep or drop fields of a reply's data by dotted path, across lists,
// leave the data they were given alone, keep the undo block and a picture, warn on a path that matched nothing, and
// refuse an index.

#include "MCP/Execute/Request/McpExecuteSelect.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/Request/McpExecuteContractOptions.h"
#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpExecuteSelectTest,
	"EngineWire.Gateway.SelectOmit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpSelectTestData
{
TSharedPtr<FJsonObject> Actor(const TCHAR* Label, const TCHAR* Class)
{
	TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
	Item->SetStringField(TEXT("label"), Label);
	Item->SetStringField(TEXT("class"), Class);
	Item->SetNumberField(TEXT("z"), 1.0);
	return Item;
}

TSharedPtr<FJsonObject> Options(const TCHAR* Key, const TArray<FString>& Paths)
{
	TArray<TSharedPtr<FJsonValue>> Values;
	for (const FString& Path : Paths)
	{
		Values.Add(MakeShared<FJsonValueString>(Path));
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetArrayField(Key, Values);
	return Out;
}

TSharedPtr<FJsonObject> Item(const TSharedPtr<FJsonObject>& Data, int32 Index)
{
	return Data->GetArrayField(TEXT("actors"))[Index]->AsObject();
}
} // namespace McpSelectTestData

bool FMcpExecuteSelectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpSelectTestData;
	TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Actors;
	Actors.Add(MakeShared<FJsonValueObject>(Actor(TEXT("Wall_1"), TEXT("StaticMeshActor"))));
	Actors.Add(MakeShared<FJsonValueObject>(Actor(TEXT("Lamp"), TEXT("PointLight"))));
	Data->SetArrayField(TEXT("actors"), Actors);
	Data->SetNumberField(TEXT("count"), 2.0);
	TSharedPtr<FJsonObject> Undo = MakeShared<FJsonObject>();
	Undo->SetBoolField(TEXT("undoable"), true);
	Data->SetObjectField(TEXT("undo"), Undo);

	TArray<FString> Warnings;
	const TSharedPtr<FJsonObject> Picked = McpExecuteSelect::Apply(
		Options(TEXT("select"), {TEXT("actors.label"), TEXT("actors[].class")}), Data, Warnings);
	TestEqual(TEXT("two paths into one list merge per item"), Item(Picked, 1)->Values.Num(), 2);
	TestEqual(TEXT("the label is kept"), Item(Picked, 0)->GetStringField(TEXT("label")), FString(TEXT("Wall_1")));
	TestFalse(TEXT("a field not selected is gone"), Picked->HasField(TEXT("count")));
	TestTrue(TEXT("the undo block stays"), Picked->HasField(TEXT("undo")));
	TestEqual(TEXT("every path matched"), Warnings.Num(), 0);

	const TSharedPtr<FJsonObject> Pruned = McpExecuteSelect::Apply(
		Options(TEXT("omit"), {TEXT("actors.z"), TEXT("count"), TEXT("nothing.here")}), Data, Warnings);
	TestFalse(TEXT("an omitted field inside a list is gone"), Item(Pruned, 0)->HasField(TEXT("z")));
	TestTrue(TEXT("the other fields stay"), Item(Pruned, 0)->HasField(TEXT("class")));
	TestFalse(TEXT("an omitted top field is gone"), Pruned->HasField(TEXT("count")));
	TestTrue(TEXT("the data given is left alone"), Item(Data, 0)->HasField(TEXT("z")) && Data->HasField(TEXT("count")));
	TestEqual(TEXT("a path that matched nothing is one warning"), Warnings.Num(), 1);
	TestTrue(TEXT("which names the fields the data does hold"),
		Warnings[0].EndsWith(TEXT("matched nothing in the reply's data. The data holds: actors, count, undo.")));

	// A caller that guessed a row's field reads which fields the rows hold, without a second call.
	Warnings.Reset();
	McpExecuteSelect::Apply(Options(TEXT("select"), {TEXT("actors.name"), TEXT("undo.steps"), TEXT("count.total")}), Data, Warnings);
	TestEqual(TEXT("three paths that matched nothing are three warnings"), Warnings.Num(), 3);
	TestTrue(TEXT("a list's rows are named"), Warnings[0].EndsWith(TEXT(" Each 'actors' row holds: label, class, z.")));
	TestTrue(TEXT("an object's fields are named"), Warnings[1].EndsWith(TEXT(" 'undo' holds: undoable.")));
	TestTrue(TEXT("a path past a plain value says nothing more"), Warnings[2].EndsWith(TEXT("in the reply's data.")));
	// A field the contract declares and this reply does not have is answered by its absence, once another path matched.
	TSharedPtr<FJsonObject> Schema;
	const FString Declared = TEXT("{\"properties\":{\"truncated\":{},\"actors\":{\"items\":{\"properties\":{\"errors\":{}}}}}}");
	TestTrue(TEXT("the schema parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Declared), Schema));
	Warnings.Reset();
	McpExecuteSelect::Apply(Options(TEXT("select"), {TEXT("actors.label"), TEXT("actors.errors"), TEXT("truncated"), TEXT("actors.nmae")}), Data, Warnings, Schema);
	TestTrue(TEXT("only the path the contract does not declare is a warning"), Warnings.Num() == 1 && Warnings[0].Contains(TEXT("'actors.nmae'")));
	Warnings.Reset();
	McpExecuteSelect::Apply(Options(TEXT("select"), {TEXT("actors.errors")}), Data, Warnings, Schema);
	TestTrue(TEXT("one that picks only such a field says it has none"), Warnings.Num() == 1 && Warnings[0].Contains(TEXT("comes only when it applies")));
	Warnings.Reset();
	McpExecuteSelect::Apply(Options(TEXT("omit"), {TEXT("actors.errors")}), Data, Warnings, Schema);
	TestEqual(TEXT("one that leaves it out has got what it asked for"), Warnings.Num(), 0);
	// An empty list has no row to lack a field: it comes back empty, where it was dropped with a warning about the path.
	const TSharedPtr<FJsonObject> NoRows = MakeShared<FJsonObject>();
	NoRows->SetArrayField(TEXT("callers"), {});
	NoRows->SetNumberField(TEXT("callerCount"), 0.0);
	for (const TCHAR* Key : {TEXT("select"), TEXT("omit")})
	{
		Warnings.Reset();
		const TSharedPtr<FJsonObject> Empty = McpExecuteSelect::Apply(Options(Key, {TEXT("callers.blueprint"), TEXT("callers.entries.node")}), NoRows, Warnings);
		TestTrue(TEXT("a path into an empty list keeps the list and warns of nothing"), Empty->HasTypedField<EJson::Array>(TEXT("callers")) && Warnings.Num() == 0);
	}
	// omit reads what select left, so its warning names those fields and not the ones select took out.
	TSharedPtr<FJsonObject> Both = Options(TEXT("select"), {TEXT("actors.label")});
	Both->SetArrayField(TEXT("omit"), Options(TEXT("omit"), {TEXT("actors.class")})->GetArrayField(TEXT("omit")));
	Warnings.Reset();
	McpExecuteSelect::Apply(Both, Data, Warnings);
	TestTrue(TEXT("omit names what select left"), Warnings.Num() == 1 && Warnings[0].EndsWith(TEXT(" Each 'actors' row holds: label.")));
	TSharedPtr<FJsonObject> Envelope = MakeShared<FJsonObject>();
	Envelope->SetBoolField(TEXT("success"), true);
	Envelope->SetStringField(TEXT("message"), TEXT("Done"));
	Envelope->SetNumberField(TEXT("count"), 1.0);
	TestEqual(TEXT("the reply's own success and message are not named as data"),
		McpExecuteSelect::FieldsAt(Envelope, TEXT("rows")), FString(TEXT(" The data holds: count.")));
	Warnings.Reset();

	// What the contract does not declare stands under details: a path that names it alone finds it there.
	const TSharedPtr<FJsonObject> Folds = MakeShared<FJsonObject>(), Under = MakeShared<FJsonObject>();
	Under->SetStringField(TEXT("exportedText"), TEXT("Begin Actor"));
	Under->SetNumberField(TEXT("count"), 9.0);
	Folds->SetNumberField(TEXT("count"), 2.0);
	Folds->SetObjectField(TEXT("details"), Under);
	const TSharedPtr<FJsonObject> Found = McpExecuteSelect::Apply(
		Options(TEXT("select"), {TEXT("exportedText"), TEXT("count"), TEXT("details.exportedText")}), Folds, Warnings);
	TestTrue(TEXT("a field folded under details is found by its own name"),
		Warnings.Num() == 0 && Found->HasTypedField<EJson::Object>(TEXT("details")) && Found->GetObjectField(TEXT("details"))->HasField(TEXT("exportedText")));
	TestTrue(TEXT("one at the top is the one there"), Found->GetNumberField(TEXT("count")) == 2.0 && Found->GetObjectField(TEXT("details"))->Values.Num() == 1);
	const TSharedPtr<FJsonObject> Without = McpExecuteSelect::Apply(Options(TEXT("omit"), {TEXT("exportedText")}), Folds, Warnings);
	TestTrue(TEXT("and left out by it"), Warnings.Num() == 0 && !Without->GetObjectField(TEXT("details"))->HasField(TEXT("exportedText")));

	// A picture rides in its own content block, so select keeps one it did not name; omit is how it is left out.
	Data->SetStringField(TEXT("imageBase64"), TEXT("QUJD"));
	Data->SetStringField(TEXT("mimeType"), TEXT("image/png"));
	const TSharedPtr<FJsonObject> Framed = McpExecuteSelect::Apply(Options(TEXT("select"), {TEXT("count")}), Data, Warnings);
	TestTrue(TEXT("select keeps a picture it did not name"), Framed->HasField(TEXT("imageBase64")) && Framed->HasField(TEXT("mimeType")));
	TestFalse(TEXT("and still drops the rest"), Framed->HasField(TEXT("actors")));
	TestFalse(TEXT("omit leaves the picture out"),
		McpExecuteSelect::Apply(Options(TEXT("omit"), {TEXT("imageBase64")}), Data, Warnings)->HasField(TEXT("imageBase64")));

	FMcpSemanticError Error;
	TestTrue(TEXT("plain paths are valid"), McpExecuteSelect::Validate(Options(TEXT("select"), {TEXT("actors[].label")}), Error));
	TestFalse(TEXT("an element index is refused"), McpExecuteSelect::Validate(Options(TEXT("omit"), {TEXT("actors[2].label")}), Error));
	TestEqual(TEXT("as INVALID_OPTIONS"), Error.GatewayCode, FString(TEXT("INVALID_OPTIONS")));
	TestFalse(TEXT("another mask is another fingerprint"),
		McpExecuteSelect::FingerprintPart(Options(TEXT("select"), {TEXT("a")})) ==
		McpExecuteSelect::FingerprintPart(Options(TEXT("omit"), {TEXT("a")})));
	// Neither is a call without its read-back, or without its play test, the call that had it; true is what leaving it out means.
	TSharedPtr<FJsonObject> Switches = MakeShared<FJsonObject>();
	Switches->SetBoolField(TEXT("verify"), true);
	TestTrue(TEXT("verify true is the call as it is"), McpExecuteContracts::FingerprintPart(Switches).IsEmpty());
	Switches->SetBoolField(TEXT("verify"), false);
	const FString Unread = McpExecuteContracts::FingerprintPart(Switches);
	Switches->SetBoolField(TEXT("verify"), true);
	Switches->SetBoolField(TEXT("generateTest"), false);
	const FString Untested = McpExecuteContracts::FingerprintPart(Switches);
	TestTrue(TEXT("verify false and generateTest false are calls of their own"), !Unread.IsEmpty() && !Untested.IsEmpty() && Unread != Untested);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
