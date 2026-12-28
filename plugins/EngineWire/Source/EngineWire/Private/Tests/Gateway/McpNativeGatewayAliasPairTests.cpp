// McpNativeGatewayAliasPairTests.cpp — a tool + action that names one record's alias (control_actor.delete_actor)
// resolves as that alias does in the capability field (FMcpCanonicalRecordIndex::FindByAliasPair).

#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Execute/McpNativeGatewayExecuteRequest.h"
#include "MCP/Execute/Request/McpNativeGatewayReservedParams.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Domains/Scripts/McpScript.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeAliasPairTest,
	"EngineWire.Gateway.AliasPair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeAliasPairTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	if (!TestTrue(TEXT("the catalog is loaded"), Index.IsLoaded()))
	{
		return false;
	}
	const FMcpCapabilityRecord* Alias = Index.FindByAliasPair(TEXT("control_actor"), TEXT("delete_actor"));
	TestTrue(TEXT("an alias written as tool and action names its record"), Alias && Alias->Id == TEXT("control_actor.delete"));
	const FMcpCapabilityRecord* Invented = Index.FindByAliasPair(TEXT("system_control"), TEXT("restart_editor"));
	TestTrue(TEXT("another tool's action under the tool callers guess"), Invented && Invented->Id == TEXT("control_editor.restart_editor"));
	TestTrue(TEXT("a tool's own action is no alias pair"), Index.FindByAliasPair(TEXT("control_actor"), TEXT("delete")) == nullptr);
	TestTrue(TEXT("an invented name nothing carries resolves nothing"),
		Index.FindByAliasPair(TEXT("control_actor"), TEXT("no_such_action")) == nullptr);

	TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
	Call->SetStringField(TEXT("tool"), TEXT("control_actor"));
	Call->SetStringField(TEXT("action"), TEXT("delete_actor"));
	FMcpGatewayExecuteRequest Request;
	FMcpSemanticError Error;
	TSharedPtr<FJsonObject> Guidance;
	TestTrue(TEXT("execute takes it"), McpParseGatewayExecuteRequest(Call, Request, Error, Guidance));
	TestEqual(TEXT("as the capability it names"), Request.CapabilityId, FString(TEXT("control_actor.delete")));
	TestTrue(TEXT("and says which name the call used"), Request.Provenance.IsValid() && Request.Provenance->HasField(TEXT("migratedFrom")));

	// An invented id whose action another namespace owns is guided to that capability, not to the nearest spelling.
	Call = MakeShared<FJsonObject>();
	Call->SetStringField(TEXT("capability"), TEXT("control_actor.get_property"));
	TestFalse(TEXT("an invented capability is refused"), McpParseGatewayExecuteRequest(Call, Request, Error, Guidance));
	const TSharedPtr<FJsonObject>* Next = nullptr;
	FString Named;
	TestTrue(TEXT("its nextCall describes the capability with that action"), Guidance.IsValid() &&
		Guidance->TryGetObjectField(TEXT("nextCall"), Next) && (*Next)->TryGetStringField(TEXT("capability"), Named) &&
		Named == TEXT("inspect.get_property"));
	// A name only its words explain is told what a search for them finds, so the caller need not send it.
	Call->SetStringField(TEXT("capability"), TEXT("blueprint.get_scs_property"));
	TestFalse(TEXT("a guessed name is refused"), McpParseGatewayExecuteRequest(Call, Request, Error, Guidance));
	TestTrue(TEXT("with the capabilities its words find"), McpHandlerUtils::GetStringArrayField(Guidance, TEXT("suggestions")).Contains(TEXT("blueprint.get_scs")));
	const FString Step = McpScript::UnknownCapability(TEXT("blueprint.get_scs_property"));
	TestTrue(TEXT("a script's step too: ") + Step, Step.Contains(TEXT("\"get scs property\" finds")) && Step.Contains(TEXT("blueprint.get_scs")));
	const FString Trace = McpScript::UnknownCapability(TEXT("inspect.trace"));
	TestTrue(TEXT("what the name's own space has comes first: ") + Trace, Trace.Contains(TEXT("finds inspect.")));
	const FMcpUnknownActionGuide Far = GatewayGuideUnknownCapability(TEXT("control_actor.make_a_lamp"), Index.GetCapabilityIds());
	FString Query;
	TestTrue(TEXT("an action nothing is near is searched by its words"), Far.NextCall.IsValid() &&
		Far.NextCall->TryGetStringField(TEXT("query"), Query) && Query == TEXT("make a lamp"));
	const auto Asked = [&Index](const TCHAR* Id)
	{
		const TSharedPtr<FJsonObject> Call = GatewayGuideUnknownCapability(Id, Index.GetCapabilityIds()).NextCall;
		FString Told;
		return Call->TryGetStringField(TEXT("query"), Told) || Call->TryGetStringField(TEXT("capability"), Told) ? Told : FString();
	};
	TestEqual(TEXT("a verb another space has does something else there: it is searched for with its noun"), Asked(TEXT("asset.save")), FString(TEXT("save asset")));
	TestEqual(TEXT("a space that names no thing is answered with the verb's own"), Asked(TEXT("control_editor.spawn")), FString(TEXT("control_actor.spawn")));
	TestEqual(TEXT("and a slip of a space with the nearest"), Asked(TEXT("blueprints.create")), FString(TEXT("blueprint.create")));
	TestEqual(TEXT("a plural is the action of its own space, not another's of that name"), Asked(TEXT("inspect.get_properties")), FString(TEXT("inspect.get_property")));
	TestEqual(TEXT("and another word for it too"), Asked(TEXT("control_actor.remove")), FString(TEXT("control_actor.delete")));
	const auto OfActors = [&Index](const TCHAR* Action)
	{
		FMcpUnknownActionGuide Guide = GatewayGuideUnknownAction(TEXT("control_actor"), Action, Index.GetLegacyActionsForTool(TEXT("control_actor")), {});
		McpSearchSupport::SuggestBySearch(Guide);
		FString Told;
		return Guide.NextCall->TryGetStringField(TEXT("query"), Told) ? Told + TEXT(": ") + FString::Join(Guide.Suggestions, TEXT(" ")) : Guide.NextCall->GetStringField(TEXT("action"));
	};
	const FString Instances = OfActors(TEXT("add_instances"));
	TestTrue(TEXT("an action like another in its verb alone is searched by its words: ") + Instances, Instances.StartsWith(TEXT("add instances: ")) && Instances.Contains(TEXT("control_actor.edit_component")));
	TestEqual(TEXT("a slip of one is that one"), OfActors(TEXT("find_by_tags")), FString(TEXT("find_by_tag")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpTidyCallTest,
	"EngineWire.Gateway.TidyCall",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpTidyCallTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const auto Tidy = [](const TCHAR* Text)
	{
		TSharedPtr<FJsonObject> Call;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString(Text)), Call);
		McpTidyCall(Call);
		return Call;
	};
	const auto At = [](const TSharedPtr<FJsonObject>& Call, const TCHAR* In, const TCHAR* Name)
	{
		const TSharedPtr<FJsonObject> Held = McpHandlerUtils::GetObjectFieldOrNull(Call, In);
		return Held.IsValid() ? Held->TryGetField(Name) : TSharedPtr<FJsonValue>();
	};
	// As a small model sent them.
	TSharedPtr<FJsonObject> Call = Tidy(TEXT(R"({"operation":"execute","tool":"manage_blueprint","action":"get_graph_details","blueprintPath":"/Game/BP","includePins":true})"));
	TestTrue(TEXT("parameters beside params are parameters"), At(Call, TEXT("params"), TEXT("blueprintPath")).IsValid() && At(Call, TEXT("params"), TEXT("includePins")).IsValid());
	FMcpGatewayExecuteRequest Request;
	FMcpSemanticError Error;
	TSharedPtr<FJsonObject> Guidance;
	TestTrue(TEXT("and reach the action"), McpParseGatewayExecuteRequest(Call, Request, Error, Guidance) && Request.Params->HasField(TEXT("blueprintPath")));
	TestEqual(TEXT("params for a named action are an execute's"), Tidy(TEXT(R"({"tool":"manage_blueprint","action":"get_graph_details","params":{"blueprintPath":"/Game/BP"}})"))->GetStringField(TEXT("operation")), FString(TEXT("execute")));
	TestFalse(TEXT("a name alone may be a describe"), Tidy(TEXT(R"({"tool":"manage_blueprint","action":"get_graph_details"})"))->HasField(TEXT("operation")));
	TestFalse(TEXT("and params with no capability a configure"), Tidy(TEXT(R"({"action":"list_tools","params":{}})"))->HasField(TEXT("operation")));
	Call = Tidy(TEXT(R"({"operation":"execute","capability":"asset.list","params":{"path":"/Game"},"path":"/Other","select":["assets.path"],"consentGrant":{},"limit":5})"));
	TestEqual(TEXT("what params holds stays"), At(Call, TEXT("params"), TEXT("path"))->AsString(), FString(TEXT("/Game")));
	TestTrue(TEXT("an option goes to options"), At(Call, TEXT("options"), TEXT("select")).IsValid());
	TestFalse(TEXT("consent is never moved"), At(Call, TEXT("params"), TEXT("consentGrant")).IsValid() || Call->HasField(TEXT("consent")));
	TestFalse(TEXT("nor a field another operation takes"), At(Call, TEXT("params"), TEXT("limit")).IsValid());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
