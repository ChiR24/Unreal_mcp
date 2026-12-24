// McpPathGateDispatchedParamsTests.cpp — the gate judges the action a call runs by the parameters that action reads. A
// folded family's variant reads only what it declares, so a content path another variant declares (sequencePath beside
// queue_render, blueprintPath beside configure_net_driver, sourceMeshPath beside create_morph_target) neither proves
// where it writes nor spares it the stance its own parameters call for; a key no record declares, which the bridge
// passes on, proves nothing either. An old name the family took in (create_blackboard_asset, spawn_sky_light) is judged as
// the variant it stands for. The same calls with the path the action does read, and from a caller not held to
// paths, are not refused for it.

#include "Core/Security/McpPrequeueGate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonValue.h"
#include "Foundation/McpPrincipalQuota.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"

namespace McpPathGateDispatchedParamsTest
{
// As the bridge asks once it has made payload action and subAction agree: the parent tool and the sub-action.
FMcpPrequeueRequest Bridge(const FMcpCapabilityPrincipal& Caller, const TCHAR* Tool, const TSharedPtr<FJsonObject>& Payload)
{
	FMcpPrequeueRequest Request;
	Request.Principal = &Caller;
	Request.DispatchAction = Tool;
	Request.Payload = Payload;
	return Request;
}

// As native execute asks: the capability, its parent tool and the action its gateway resolved.
FMcpPrequeueRequest Native(const FMcpCapabilityPrincipal& Caller, const TCHAR* Id, const TCHAR* Tool, const TCHAR* Action,
                           const TSharedPtr<FJsonObject>& Payload)
{
	FMcpPrequeueRequest Request = Bridge(Caller, Tool, Payload);
	Request.CapabilityId = Id;
	Request.ResolvedAction = Action;
	return Request;
}

FMcpAuthorizationDecision Decide(const FMcpPrequeueRequest& Request)
{
	return McpPrequeueGate::Authorize(Request);
}

FString Code(const FMcpPrequeueRequest& Request)
{
	const FMcpAuthorizationDecision Decision = Decide(Request);
	return Decision.bAllowed ? FString(TEXT("allowed")) : Decision.ErrorCode;
}

bool Lists(const TArray<FString>& Params, const TCHAR* Name)
{
	return Params.ContainsByPredicate([Name](const FString& Param) { return Param.Equals(Name, ESearchCase::IgnoreCase); });
}

FMcpAuthorizationDecision Cover(const FMcpCapabilityPrincipal& Caller, const FMcpCapabilityDemand& Demand,
                                const TSharedPtr<FJsonObject>& Payload)
{
	return McpCapabilityAuthorization::CheckPathCoverage(
		Caller, Demand, McpCapabilityAuthorization::CollectPayloadPaths(Payload, true));
}
} // namespace McpPathGateDispatchedParamsTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateDispatchedParamsTest, "EngineWire.PathGate.DispatchedParams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPathGateDispatchedParamsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateDispatchedParamsTest;
	if (!TestTrue(TEXT("capability store is ready"), FMcpCapabilityStore::Get().IsReady()))
	{
		return false;
	}
	FMcpPrincipalQuotaLedger::Get().Reset();
	const TArray<EMcpCapabilityScope> Scopes{ EMcpCapabilityScope::Read, EMcpCapabilityScope::Write, EMcpCapabilityScope::Destructive };
	const FMcpCapabilityPrincipal A = McpTestPrincipal(TEXT("scoped:dispatched-a"), Scopes, { TEXT("/Game/TeamA") });
	const FMcpCapabilityPrincipal Owner = McpTestPrincipal(TEXT("scoped:dispatched-owner"), Scopes, {});
	const FString Refused = TEXT("PATH_NOT_PERMITTED");
	const FString Allowed = TEXT("allowed");

	// queue_render reads a job id, never the sequencePath create_render_job declares: that path shows nothing of what it
	// queues, and with no content path of its own the variant stands on the family's stance (confined: the render queue
	// keeps a held caller to its own jobs).
	{
		const TSharedPtr<FJsonObject> Queue = McpTestFields({ { TEXT("subAction"), TEXT("queue_render") },
			{ TEXT("jobId"), TEXT("0123456789ABCDEF0123456789ABCDEF") }, { TEXT("sequencePath"), TEXT("/Game/TeamA/Seq/LS_Shot") } });
		const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Bridge(A, TEXT("manage_sequence"), Queue));
		TestTrue(TEXT("queue_render: what it reads is known"), Demand.bTargetParamsKnown);
		TestTrue(TEXT("queue_render reads jobId"), Lists(Demand.TargetParams, TEXT("jobId")));
		TestFalse(TEXT("queue_render does not read sequencePath"), Lists(Demand.TargetParams, TEXT("sequencePath")));
		TestFalse(TEXT("queue_render declares no content path"), Demand.bDeclaresPathParameter);
		TestEqual(TEXT("the family's stance holds queue_render"), Demand.HeldRefusedBy, FString());
		TestEqual(TEXT("a held caller queues by job id alone"),
			Code(Bridge(A, TEXT("manage_sequence"), McpTestFields({ { TEXT("subAction"), TEXT("queue_render") },
				{ TEXT("jobId"), TEXT("0123456789ABCDEF0123456789ABCDEF") } }))), Allowed);

		const FMcpCapabilityDemand NativeDemand = McpPrequeueGate::ResolveDemand(Native(A, TEXT("sequence.mrq.create_render_job"),
			TEXT("manage_sequence"), TEXT("queue_render"), McpTestFields({ { TEXT("control"), TEXT("queue") },
				{ TEXT("jobId"), TEXT("0123456789ABCDEF0123456789ABCDEF") }, { TEXT("sequencePath"), TEXT("/Game/TeamA/Seq/LS_Shot") } })));
		TestFalse(TEXT("native: the resolved queue_render does not read sequencePath"), Lists(NativeDemand.TargetParams, TEXT("sequencePath")));
		TestFalse(TEXT("native: queue_render declares no content path"), NativeDemand.bDeclaresPathParameter);
	}

	// create_render_job reads sequencePath; a path under jobId, which only the other variants read, proves nothing.
	{
		const TSharedPtr<FJsonObject> Decoy = McpTestFields({ { TEXT("subAction"), TEXT("create_render_job") },
			{ TEXT("jobName"), TEXT("R12") }, { TEXT("jobId"), TEXT("/Game/TeamA/Seq/LS_Shot") } });
		const FMcpAuthorizationDecision Decision = Decide(Bridge(A, TEXT("manage_sequence"), Decoy));
		TestFalse(TEXT("create_render_job with a path only queue_render's jobId carries is refused"), Decision.bAllowed);
		TestEqual(TEXT("refused with the path code"), Decision.ErrorCode, Refused);
		TestTrue(TEXT("the refusal says the path was under a parameter this action does not read"),
			Decision.Message.Contains(TEXT("does not read")));
		TestEqual(TEXT("positive control: with its own sequencePath it is not refused"),
			Code(Bridge(A, TEXT("manage_sequence"), McpTestFields({ { TEXT("subAction"), TEXT("create_render_job") },
				{ TEXT("jobName"), TEXT("R12") }, { TEXT("sequencePath"), TEXT("/Game/TeamA/Seq/LS_Shot") } }))), Allowed);
	}

	// configure_net_driver writes the engine ini; blueprintPath is what the family's Blueprint variants read.
	{
		const TSharedPtr<FJsonObject> Driver = McpTestFields({ { TEXT("subAction"), TEXT("configure_net_driver") },
			{ TEXT("maxClientRate"), TEXT("15000") }, { TEXT("blueprintPath"), TEXT("/Game/TeamA/BP_Net") } });
		const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Bridge(A, TEXT("manage_networking"), Driver));
		TestTrue(TEXT("configure_net_driver is refused by its own action"), Demand.HeldRefusedBy.Contains(TEXT("configure_net_driver")));
		TestEqual(TEXT("configure_net_driver beside a Team A blueprintPath is refused (bridge)"),
			Code(Bridge(A, TEXT("manage_networking"), Driver)), Refused);
		TestEqual(TEXT("configure_net_driver beside a Team A blueprintPath is refused (native)"),
			Code(Native(A, TEXT("manage_networking.configure_replication"), TEXT("manage_networking"), TEXT("configure_net_driver"),
				McpTestFields({ { TEXT("setting"), TEXT("net_driver") }, { TEXT("maxClientRate"), TEXT("15000") },
					{ TEXT("blueprintPath"), TEXT("/Game/TeamA/BP_Net") } }))), Refused);
		TestEqual(TEXT("positive control: a caller not held to paths is not refused it"),
			Code(Bridge(Owner, TEXT("manage_networking"), Driver)), Allowed);
		const TSharedPtr<FJsonObject> Replicated = McpTestFields({ { TEXT("subAction"), TEXT("set_property_replicated") },
			{ TEXT("blueprintPath"), TEXT("/Game/TeamA/BP_Net") }, { TEXT("propertyName"), TEXT("Health") } });
		const FMcpCapabilityDemand Own = McpPrequeueGate::ResolveDemand(Bridge(A, TEXT("manage_networking"), Replicated));
		TestTrue(TEXT("positive control: set_property_replicated reads blueprintPath"), Lists(Own.TargetParams, TEXT("blueprintPath")));
		TestEqual(TEXT("positive control: set_property_replicated on Team A's Blueprint is not refused"),
			Code(Bridge(A, TEXT("manage_networking"), Replicated)), Allowed);
	}

	// create_morph_target reads skeletalMeshPath; sourceMeshPath is the import variant's.
	{
		const TSharedPtr<FJsonObject> Morph = McpTestFields({ { TEXT("subAction"), TEXT("create_morph_target") },
			{ TEXT("morphTargetName"), TEXT("Smile") }, { TEXT("sourceMeshPath"), TEXT("/Game/TeamA/SK_Body") } });
		TestEqual(TEXT("create_morph_target with only import's sourceMeshPath is refused"),
			Code(Bridge(A, TEXT("animation_physics"), Morph)), Refused);
		Morph->SetStringField(TEXT("skeletalMeshPath"), TEXT("/Game/TeamA/SK_Body"));
		TestEqual(TEXT("positive control: with its own skeletalMeshPath it is not refused"),
			Code(Bridge(A, TEXT("animation_physics"), Morph)), Allowed);
	}

	// A key no record declares: the bridge passes it on, and no handler reads it as where it writes.
	{
		const TSharedPtr<FJsonObject> Tree = McpTestFields({ { TEXT("subAction"), TEXT("create_behavior_tree") },
			{ TEXT("name"), TEXT("BT_R12") }, { TEXT("notes"), TEXT("/Game/TeamA/AI") } });
		TestEqual(TEXT("a path under an undeclared key does not prove the target"), Code(Bridge(A, TEXT("manage_ai"), Tree)), Refused);
		TestEqual(TEXT("positive control: a caller not held to paths is not refused it"),
			Code(Bridge(Owner, TEXT("manage_ai"), Tree)), Allowed);
		TestEqual(TEXT("positive control: the declared path is read whatever its case"),
			Code(Bridge(A, TEXT("manage_ai"), McpTestFields({ { TEXT("subAction"), TEXT("create_behavior_tree") },
				{ TEXT("name"), TEXT("BT_R12") }, { TEXT("PATH"), TEXT("/Game/TeamA/AI") } }))), Allowed);
		TestEqual(TEXT("positive control: nor by savePath, which it reads when path is absent"),
			Code(Bridge(A, TEXT("manage_ai"), McpTestFields({ { TEXT("subAction"), TEXT("create_behavior_tree") },
				{ TEXT("name"), TEXT("BT_R12") }, { TEXT("savePath"), TEXT("/Game/TeamA/AI") } }))), Allowed);
	}

	// Old names a family took in, which are none of its variants' actions: create_blackboard_asset pins kind blackboard,
	// which reads path (savePath is the create variant's); spawn_sky_light pins nothing and is the selector's default.
	{
		const TSharedPtr<FJsonObject> Decoy = McpTestFields({ { TEXT("subAction"), TEXT("create_blackboard_asset") },
			{ TEXT("name"), TEXT("BB_R12") }, { TEXT("savePath"), TEXT("/Game/TeamA") } });
		const TSharedPtr<FJsonObject> Own = McpTestFields({ { TEXT("subAction"), TEXT("create_blackboard_asset") },
			{ TEXT("name"), TEXT("BB_R12") }, { TEXT("path"), TEXT("/Game/TeamA") } });
		const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Bridge(A, TEXT("manage_ai"), Decoy));
		TestTrue(TEXT("create_blackboard_asset: what it reads is known"), Demand.bTargetParamsKnown);
		TestTrue(TEXT("it reads path"), Lists(Demand.TargetParams, TEXT("path")));
		TestFalse(TEXT("and not savePath"), Lists(Demand.TargetParams, TEXT("savePath")));
		TestEqual(TEXT("create_blackboard_asset with only a savePath is refused (bridge)"), Code(Bridge(A, TEXT("manage_ai"), Decoy)), Refused);
		TestEqual(TEXT("create_blackboard_asset with only a savePath is refused (native)"),
			Code(Native(A, TEXT("manage_ai.create_behavior_tree"), TEXT("manage_ai"), TEXT("create_blackboard_asset"),
				McpTestFields({ { TEXT("kind"), TEXT("blackboard") }, { TEXT("name"), TEXT("BB_R12") },
					{ TEXT("savePath"), TEXT("/Game/TeamA") } }))), Refused);
		TestEqual(TEXT("positive control: with its own path it is not refused"), Code(Bridge(A, TEXT("manage_ai"), Own)), Allowed);
		TestEqual(TEXT("positive control: a caller not held to paths is not refused it"), Code(Bridge(Owner, TEXT("manage_ai"), Decoy)), Allowed);
		const FMcpCapabilityDemand Sky = McpPrequeueGate::ResolveDemand(Bridge(A, TEXT("build_environment"),
			McpTestFields({ { TEXT("subAction"), TEXT("spawn_sky_light") } })));
		TestTrue(TEXT("spawn_sky_light: what it reads is known"), Sky.bTargetParamsKnown);
		TestTrue(TEXT("what the default variant reads"), Lists(Sky.TargetParams, TEXT("cubemapPath")));
	}

	// The coverage rule alone: a target counts under a parameter the action reads, inside its value too.
	{
		FMcpCapabilityDemand Demand;
		Demand.RequiredScope = EMcpCapabilityScope::Write;
		Demand.CapabilityId = TEXT("coverage.test");
		Demand.bDeclaresPathParameter = true;
		Demand.TargetParams = { TEXT("items") };
		Demand.bTargetParamsKnown = true;
		const auto Items = [](const TCHAR* Key)
		{
			const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
			TArray<TSharedPtr<FJsonValue>> List;
			List.Add(MakeShared<FJsonValueObject>(McpTestFields({ { TEXT("assetPath"), TEXT("/Game/TeamA/X") } })));
			Payload->SetArrayField(Key, List);
			return Payload;
		};
		const FMcpPayloadPathScan Scan = McpCapabilityAuthorization::CollectPayloadPaths(Items(TEXT("items")), true);
		TestTrue(TEXT("a nested target is kept under its top-level key"), Scan.TargetKeys.Num() == 1 && Scan.TargetKeys[0] == TEXT("items"));
		TestTrue(TEXT("a target inside a read parameter's value counts"), Cover(A, Demand, Items(TEXT("items"))).bAllowed);
		TestFalse(TEXT("the same target under another key does not"), Cover(A, Demand, Items(TEXT("other"))).bAllowed);
		TestFalse(TEXT("a key that names content is no parameter the action reads"),
			Cover(A, Demand, McpTestFields({ { TEXT("/Game/TeamA/X"), TEXT("1") } })).bAllowed);
		Demand.bTargetParamsKnown = false;
		TestTrue(TEXT("with what the action reads unknown, a target under any key counts, as before"),
			Cover(A, Demand, Items(TEXT("other"))).bAllowed);
	}

	FMcpPrincipalQuotaLedger::Get().Reset();
	return true;
}
#endif
