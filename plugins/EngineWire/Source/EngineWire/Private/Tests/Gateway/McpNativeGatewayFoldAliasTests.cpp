// McpNativeGatewayFoldAliasTests.cpp — an alias a folded member declared runs that member. Its pair carries the alias
// (legacyIds[n].aliases), so McpRequestedLegacyAction names the pair and its pins and dispatch apply as they do for the
// old name: blueprint.add_component_to_blueprint (add_scs_component's) was refused for the selector edit_scs requires.

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "MCP/DynamicTools/McpDynamicToolManager.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Registry/McpToolRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

namespace
{
// An execute call by add_scs_component's alias, in the capability field or as tool and action, with what that
// variant requires and, when given, a selector value of the caller's own.
TSharedPtr<FJsonObject> FoldAliasCall(bool bAsToolAndAction, const TCHAR* Edit = nullptr)
{
	TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
	if (bAsToolAndAction)
	{
		Call->SetStringField(TEXT("tool"), TEXT("blueprint"));
		Call->SetStringField(TEXT("action"), TEXT("add_component_to_blueprint"));
	}
	else
	{
		Call->SetStringField(TEXT("capability"), TEXT("blueprint.add_component_to_blueprint"));
	}
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("blueprintPath"), TEXT("/Game/FoldAliasProbe/BP_Probe"));
	Params->SetStringField(TEXT("componentName"), TEXT("Mesh"));
	Params->SetStringField(TEXT("componentClass"), TEXT("StaticMeshComponent"));
	if (Edit)
	{
		Params->SetStringField(TEXT("edit"), Edit);
	}
	Call->SetObjectField(TEXT("params"), Params);
	return Call;
}

// The plan execute makes of a call; null when it is taken, else the refusal.
TSharedPtr<FJsonObject> FoldAliasRefusal(const TSharedPtr<FJsonObject>& Call, FMcpGatewayExecutePlan& Plan)
{
	FMcpDynamicToolManager Tools;
	Tools.Initialize(FMcpToolRegistry::Get(), true);
	FMcpReceiptContext Context;
	return ValidateAndResolveGatewayExecute(Call, FMcpToolRegistry::Get(), Tools, Context, Plan);
}

// The refusal's errorCode; empty when the call is taken.
FString FoldAliasPlan(const TSharedPtr<FJsonObject>& Call, FMcpGatewayExecutePlan& Plan)
{
	const TSharedPtr<FJsonObject> Refusal = FoldAliasRefusal(Call, Plan);
	FString Code;
	if (Refusal.IsValid() && !Refusal->TryGetStringField(TEXT("errorCode"), Code))
	{
		Code = TEXT("REFUSED");
	}
	return Code;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpNativeFoldAliasTest,
	"EngineWire.Gateway.FoldAlias",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpNativeFoldAliasTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
	if (!TestTrue(TEXT("the catalog is loaded"), Index.IsLoaded()))
	{
		return false;
	}
	const bool Forms[] = {false, true};
	for (const bool bAsToolAndAction : Forms)
	{
		FMcpGatewayExecutePlan Plan;
		TestEqual(TEXT("execute takes the alias with no selector"), FoldAliasPlan(FoldAliasCall(bAsToolAndAction), Plan), FString());
		TestEqual(TEXT("as its family"), Plan.CapabilityId, FString(TEXT("blueprint.edit_scs")));
		TestEqual(TEXT("running the variant that declared it, by that variant's own action"), Plan.LegacyAction, FString(TEXT("add_scs_component")));
		FString Edit;
		TestTrue(TEXT("with the selector its pair pins"),
			Plan.Arguments.IsValid() && Plan.Arguments->TryGetStringField(TEXT("edit"), Edit) && Edit == TEXT("add_scs_component"));
	}
	FMcpGatewayExecutePlan Contradicted;
	TestEqual(TEXT("a selector the alias contradicts is refused, as it is for the old name"),
		FoldAliasPlan(FoldAliasCall(false, TEXT("reparent")), Contradicted), FString(TEXT("INVALID_PARAMETER_VALUE")));

	// A misspelt name: the text lists the parameters allowedParameters does, those of the member the call runs. It listed the
	// whole family's, its first two dozen by likeness, so a create_node was told of nodeId and toNodeId.
	const TSharedPtr<FJsonObject> Misspelt = FoldAliasCall(false);
	Misspelt->GetObjectField(TEXT("params"))->SetStringField(TEXT("componentNam"), TEXT("Mesh"));
	FMcpGatewayExecutePlan Unread;
	const TSharedPtr<FJsonObject> Refusal = FoldAliasRefusal(Misspelt, Unread);
	FString Text, Listed;
	if (TestTrue(TEXT("a misspelt parameter is refused in words"), Refusal.IsValid() && Refusal->TryGetStringField(TEXT("message"), Text) && Text.Split(TEXT("allowed: "), nullptr, &Listed)))
	{
		Listed.LeftInline(Listed.Find(TEXT(")")));
		TArray<FString> Names;
		Listed.ParseIntoArray(Names, TEXT(", "));
		TArray<FString> Allowed;
		Refusal->TryGetStringArrayField(TEXT("allowedParameters"), Allowed);
		Names.Sort();
		Allowed.Sort();
		TestEqual(TEXT("the text and allowedParameters list the same names"), FString::Join(Names, TEXT(" ")), FString::Join(Allowed, TEXT(" ")));
	}
	// A wrong value of a parameter that is there is told what it takes, not the names of others.
	const TSharedPtr<FJsonObject> Wrong = MakeShared<FJsonObject>();
	Wrong->SetStringField(TEXT("capability"), TEXT("control_actor.set_actor_collision"));
	Wrong->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
	Wrong->GetObjectField(TEXT("params"))->SetStringField(TEXT("actorName"), TEXT("Probe"));
	Wrong->GetObjectField(TEXT("params"))->SetStringField(TEXT("collisionEnabled"), TEXT("Sometimes"));
	const TSharedPtr<FJsonObject> Value = FoldAliasRefusal(Wrong, Unread);
	TestTrue(TEXT("a wrong value names no other parameter, and its own describe"), Value.IsValid() && !Value->HasField(TEXT("suggestions")) && !Value->HasField(TEXT("allowedParameters")) &&
		Value->HasField(TEXT("nextCall")) && Value->GetObjectField(TEXT("nextCall"))->GetStringField(TEXT("param")) == TEXT("collisionEnabled"));

	// Unchanged: a pair the action names, the primary's own alias, and an alias whose last segment names a pair.
	const FMcpCapabilityRecord* Scs = Index.FindById(TEXT("blueprint.edit_scs"));
	const FMcpCapabilityRecord* Delete = Index.FindById(TEXT("control_actor.delete"));
	const FMcpCapabilityRecord* Volume = Index.FindById(TEXT("manage_level_structure.create_volume"));
	if (!TestTrue(TEXT("the records are in the catalog"), Scs && Delete && Volume))
	{
		return false;
	}
	TSharedPtr<FJsonObject> Named = FoldAliasCall(false);
	Named->SetStringField(TEXT("tool"), TEXT("manage_blueprint"));
	Named->SetStringField(TEXT("action"), TEXT("modify_scs"));
	TestEqual(TEXT("an action naming a pair wins over the alias"), McpRequestedLegacyAction(Named, *Scs), FString(TEXT("modify_scs")));
	TSharedPtr<FJsonObject> PrimaryAlias = MakeShared<FJsonObject>();
	PrimaryAlias->SetStringField(TEXT("capability"), TEXT("control_actor.delete_actor"));
	TestEqual(TEXT("the primary's own alias runs the primary"),
		McpResolveDispatchAction(*Delete, McpRequestedLegacyAction(PrimaryAlias, *Delete), MakeShared<FJsonObject>(), TEXT("delete")),
		FString(TEXT("delete")));
	TSharedPtr<FJsonObject> PairAlias = MakeShared<FJsonObject>();
	PairAlias->SetStringField(TEXT("capability"), TEXT("manage_level_structure.create_trigger_volume"));
	TestEqual(TEXT("an alias whose last segment names a pair keeps that pair"),
		McpRequestedLegacyAction(PairAlias, *Volume), FString(TEXT("create_trigger_volume")));

	// A family whose primary is none of its members runs its selector's default when the call leaves the selector out.
	TSharedPtr<FJsonObject> State = MakeShared<FJsonObject>();
	State->SetStringField(TEXT("capability"), TEXT("inspect.get_editor_state"));
	State->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
	FMcpGatewayExecutePlan StatePlan;
	TestEqual(TEXT("get_editor_state with no editorState is taken"), FoldAliasPlan(State, StatePlan), FString());
	TestEqual(TEXT("as world_settings"), StatePlan.LegacyAction, FString(TEXT("get_world_settings")));

	// A call naming a tool and no action is pointed at the one action whose inputs declare every param sent.
	TSharedPtr<FJsonObject> FinderParams = MakeShared<FJsonObject>();
	FinderParams->SetStringField(TEXT("memberClass"), TEXT("GameplayAbility"));
	FinderParams->SetStringField(TEXT("words"), TEXT("end ability"));
	TestEqual(TEXT("the function finder's params fit inspect_graph"), McpToolActionFitting(TEXT("manage_blueprint"), FinderParams),
		FString(TEXT("inspect_graph")));
	TSharedPtr<FJsonObject> Shared = MakeShared<FJsonObject>();
	Shared->SetStringField(TEXT("blueprintPath"), TEXT("/Game/BP_X"));
	TestEqual(TEXT("params many actions take fit none in particular"), McpToolActionFitting(TEXT("manage_blueprint"), Shared), FString());
	// Neither a tool nor a capability: the params alone point at the one capability that declares them all.
	const FMcpCapabilityRecord* Fits = McpRecordFitting(FString(), FinderParams);
	TestEqual(TEXT("the finder's params alone fit inspect_graph"), Fits ? Fits->Id : FString(), FString(TEXT("blueprint.inspect_graph")));
	TestNull(TEXT("params many capabilities take fit none"), McpRecordFitting(FString(), Shared));
	FMcpDynamicToolManager Configure;
	Configure.Initialize(FMcpToolRegistry::Get(), true);
	const TSharedPtr<FJsonObject> Unknown = Configure.HandleAction(TEXT("get_active_tasks"), MakeShared<FJsonObject>(), nullptr);
	TestTrue(TEXT("an unknown configure action is answered with those there are, and a call to make next: ") + GetJsonStringField(Unknown, TEXT("error")),
		GetJsonStringField(Unknown, TEXT("error")).Contains(TEXT("get_task_result")) && Unknown->HasField(TEXT("nextCall")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
