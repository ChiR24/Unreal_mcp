// McpNativeGatewayDefinition.cpp — static 'unreal' gateway tool definition

#include "MCP/Gateway/McpNativeGatewayDefinition.h"
#include "MCP/Registry/McpSchemaBuilder.h"
#include "MCP/Protocol/McpJsonRpc.h"

TSharedPtr<FJsonObject> BuildUnrealGatewayToolDefinition()
{
	// Closed at the gateway level and for consent and options (execute refuses any other option key as
	// UNSUPPORTED_OPTION anyway); params stays open because its keys are per-action.
	auto InputSchema = FMcpSchemaBuilder()
		.StringEnum(TEXT("operation"),
			{ TEXT("search"), TEXT("describe"), TEXT("execute"), TEXT("configure") },
			TEXT("search finds capabilities by plain words. describe returns one capability's exact contract, "
				"or browses one level when given no selector. execute runs one validated action. "
				"configure enables or disables internal tool groups."))
		.String(TEXT("query"), TEXT("2-4 plain words naming the verb and the object, e.g. 'spawn actor', 'add variable blueprint', 'save level'. Matched against action names, topics, family, domain and summary; full sentences and filler words rank worse."))
		.String(TEXT("goal"), TEXT("search: the whole task in the user's own words, beside query. It is ranked too, and the capabilities that do the whole job come back under forGoal, so a search for one step still shows them."))
		// Read by describe and execute; undeclared here, the ID every search row and nextCall carries was no legal field.
		.String(TEXT("capability"), TEXT("Exact canonical capability id (or declared alias) copied from a search row or describe response, e.g. blueprint.create. Preferred selector for describe and execute; never guessed."))
		.String(TEXT("domain"), TEXT("Capability domain to browse or filter by. Call describe with no selector to list domains."))
		.String(TEXT("family"), TEXT("Capability family inside a domain. Call describe with a domain to list its families."))
		.StringEnum(TEXT("intent"), { TEXT("world.query"), TEXT("world.compile"), TEXT("asset.compile"), TEXT("rig.compile"),
				TEXT("sim.compile"), TEXT("render.compile"), TEXT("audio.compile"), TEXT("logic.compile"), TEXT("verify.prove"),
				TEXT("patch.apply"), TEXT("job.poll"), TEXT("session.commit") },
			TEXT("The intent family: the verb a request is, one of 12. search filters by it and groups each first page by it "
				"(intents[]); describe with only an intent lists that family's capabilities, and describe with no selector lists the 12."))
		.StringEnum(TEXT("grammar"), { TEXT("gbnf"), TEXT("json-schema") },
			TEXT("describe with a capability: the decoding grammar of its execute call instead of the contract. gbnf is a GBNF "
				"grammar (llama.cpp, XGrammar) and json-schema a JSON Schema (XGrammar, Outlines, vLLM): a local runner holds the "
				"model's call to it, so the call names only declared parameters with values of their declared types."))
		.StringEnum(TEXT("effect"), { TEXT("read"), TEXT("write"), TEXT("destructive") },
			TEXT("Filter search results by declared behavior effect."))
		.String(TEXT("tool"), TEXT("Exact parent tool name copied from a describe response (parentTool) or a nextCall. Always paired with action; never guessed."))
		.String(TEXT("action"), TEXT("Exact action name copied from a describe response or a nextCall. For configure, this is a manage_tools action."))
		.String(TEXT("param"), TEXT("Exact parameter name to inspect on one capability. Use with describe plus capability (or tool and action); returns that single parameter's schema plus, when the capability needs consent, a fresh consentGrant, in a reply far smaller than a full describe: the cheap way to a new grant after CONSENT_REUSED."))
		.OpenObject(TEXT("params"), TEXT("Parameters for execute or configure: an object whose keys are exactly the parameter names describe listed for this action, with the same casing. Never include action or subAction here."))
		.ClosedObject(TEXT("consent"),
			TEXT("Per-call consent grant for a capability whose policy.consent is not 'none'. Bound to one "
				"capability and one call; never persisted, inherited or reused. Read the exact grant from "
				"describe.consentGrant — including its nonce — and echo it back verbatim. Replaying a grant "
				"is refused with CONSENT_REUSED, and one whose nonce this server did not mint for that capability "
				"with CONSENT_NOT_ISSUED. A fresh grant needs no full describe: describe with capability and param "
				"(any one parameter it takes) returns one in a small reply. Use with execute only."),
			[](FMcpSchemaBuilder& Sub)
			{
				Sub.String(TEXT("capability"),
					TEXT("Exact canonical capability ID this grant authorizes, as returned by describe."))
					.StringEnum(TEXT("acknowledge"), { TEXT("explicit"), TEXT("elevated") },
						TEXT("Acknowledgement strength. 'explicit' satisfies an explicit policy; 'elevated' "
							"is required by a destructive policy and also satisfies explicit."))
					.String(TEXT("nonce"),
						TEXT("Single-use token describe minted for this capability. Required: echo it back "
							"exactly as received. One already used is CONSENT_REUSED; a missing, made-up or "
							"too old one is CONSENT_NOT_ISSUED (describe again: with param, the reply is small)."))
					.Required({ TEXT("capability"), TEXT("acknowledge"), TEXT("nonce") });
			})
		// Read by McpNativeGatewayExecuteRequest.cpp; undeclared here, a schema-driven
		// client had no legal way to send an idempotency key or a timeout.
		.ClosedObject(TEXT("options"),
			TEXT("Execution controls for execute only; never put these inside params. Honored keys: "
				"idempotencyKey, expectedCatalogRevision, expectedRevisions, timeoutMs, pageCursor, expect, require, aggregate, select, omit, maxReplyChars, verify, generateTest, afterPlay."),
			[](FMcpSchemaBuilder& Sub)
			{
				Sub.String(TEXT("idempotencyKey"),
					TEXT("Client-chosen key. A repeated execute with the same key and params returns the "
						"recorded receipt instead of running the action again."))
					.String(TEXT("expectedCatalogRevision"),
						TEXT("Refuse to run unless the catalog revision still equals this value; read it "
							"from any search or describe response."))
					.ClosedObject(TEXT("expectedRevisions"),
						TEXT("Live editor-state revisions to pin, as the ue://state/revisions resource reports them; "
							"the call is refused with STALE_STATE when one has moved."),
						[](FMcpSchemaBuilder& Revisions)
						{
							Revisions.Integer(TEXT("selection"), FString(), 1)
								.Integer(TEXT("level"), FString(), 1)
								.Integer(TEXT("assetRegistry"), FString(), 1)
								.Integer(TEXT("package"), FString(), 1);
						})
					.Integer(TEXT("timeoutMs"), TEXT("Deadline for this call in milliseconds."), 1, 600000)
					.String(TEXT("pageCursor"),
						TEXT("Read the next page of a result too large for one reply: the cursor its page block named, sent with "
							"the same capability and params (page.nextCall is that call). Nothing runs again. To filter, sort, count or "
							"group every row at once instead of reading pages, send page.queryCall (system_control query_result on "
							"page.handle)."), 1, 64)
					.StringArray(TEXT("expect"),
						TEXT("What should hold once the call succeeds, judged in the editor: relations (Lamp on Table, A inside B, "
							"A nextTo B, A against B (its back to B), A facing B, A near B within 50, Cam looksLike Look within 0.05: what camera "
							"Cam sees against the look kept by inspect capture_look, by mean FLIP error), comparisons (Cube.location.z in 0..10, "
							"Lamp.LightComponent.Intensity > 1000), predicates (A exists, A hidden, A visible, /Game/BP_Door compiles), "
							"logged \"text\" (logged during the call, or since Play began in the running game; logged \"Ready\" == 1 "
							"counts) and noWarnings, combined with not, and, or and parentheses; inPlay A is judged in the running game "
							"only (by the Play test the call keeps); names with spaces in double quotes. The reply's expectations[] "
							"gives each verdict (ok, failed, unknown, or deferred for inPlay) with what was found and, for a failure, "
							"the call that fixes it. A failed expectation never undoes the call."), 1, 16, 300)
					.StringArray(TEXT("require"),
						TEXT("What must hold before the call runs, in the same language as expect (without noWarnings). When one "
							"fails or cannot be judged yet, nothing runs: PRECONDITION_FAILED names each unmet requirement."),
						1, 16, 300)
					.ClosedObject(TEXT("aggregate"),
						TEXT("Count a list the reply would carry whole, instead of reading it: the list (field, default the largest) "
							"comes back empty and the reply's aggregate gives its total and, with groupBy, each value's count, most "
							"common first, with a few of each by name. How many actors of each class: aggregate {groupBy: 'class'}."),
						[](FMcpSchemaBuilder& Aggregate)
						{
							Aggregate.String(TEXT("field"), TEXT("The list to count, one inside an object by its dotted path (widgetInfo.widgets); default the largest list in the reply."), 1, 64)
								.String(TEXT("groupBy"), TEXT("A field of the list's items to count by, such as class or type. label, name and "
									"actorName count by their stem: Wall_12 and Wall_3 count as Wall; a row with no label counts by its name, "
									"one with no class by its classPath or className."), 1, 64)
								.Integer(TEXT("sample"), TEXT("Items named per group (or in all, without groupBy): 0-10, default 3."), 0, 10)
								.Integer(TEXT("groupOffset"), TEXT("With groupBy: skip this many groups, most common first; a reply with more than 50 groups names the next offset (nextGroupOffset)."), 0, 100000);
						})
						.StringArray(TEXT("select"),
							TEXT("Keep only these fields of the reply's data: dotted paths that cross lists (actors.label). A picture the call returns stays: omit imageBase64 to leave it out."), 1, 32, 128)
						.StringArray(TEXT("omit"), TEXT("Drop these fields of the reply's data, named as select names them; after select."), 1, 32, 128)
						.Integer(TEXT("maxReplyChars"), TEXT("Keep the reply's data under this many characters: details go first, then the largest list pages (every list in turn when the others alone are too large), then long strings are cut, then the largest fields are left out; cuts names each. With select or omit it counts what they keep. A picture is not counted and never cut."), 1000, 100000)
						.Boolean(TEXT("verify"), TEXT("false skips comparing a write's read-back with what it sent (receipt.verified, mismatches); on by default."))
						.Boolean(TEXT("generateTest"), TEXT("A write whose expectations all hold in the editor keeps them (with the requirements still true after it) "
							"as a play test, judged in the running game by control_editor run_play_tests and as Unreal Automation test "
							"EngineWire.Generated (reply playTest); false keeps none. On by default."))
						.Boolean(TEXT("afterPlay"), TEXT("true: while Play In Editor runs, the call waits instead of being refused, and runs by itself the moment Play "
							"has ended, before anything else (the next Play too): for an editor several sessions or a player share. It is answered "
							"at once with a task; manage_tools get_task_result reads its result, cancel_task takes it back."));
			})
		.Integer(TEXT("limit"), TEXT("Maximum rows per page. search: 12 by default. describe: a listing of domains, families or a family's capabilities shows 50 rows unless limit is set, and a tool's action list is whole."), 1, 25)
		.Integer(TEXT("offset"), TEXT("Zero-based offset into search results or into a describe listing (domains, families, a family's capabilities or a tool's actions). Defaults to 0."), 0)
		.String(TEXT("cursor"), TEXT("Opaque search cursor from a previous response nextCursor. Supersedes offset."))
		.Integer(TEXT("maxBytes"), TEXT("search: the most characters a page may take; rows are dropped from the end until it fits. describe: the longest contract a family of actions answers whole (12000 by default); a longer one lists its members instead, each with what it does, its parameters and the nextCall that describes it."), 512, 262144)
		.Required({ TEXT("operation") })
		.Closed()
		.Build();

	auto Tool = MakeShared<FJsonObject>();
	Tool->SetStringField(TEXT("name"), TEXT("unreal"));
	// The description every client lists the tool by; the stdio proxy serves the copy it last read from here. A client may
	// cut it (2,048 characters in one), and some show a model nothing else, so it names what the editor's areas are.
	// tests/unit/plugin/opening_text_contracts.test.ts holds both the length and the areas.
	Tool->SetStringField(TEXT("description"),
		TEXT("Unreal Engine editor automation for levels, actors, Blueprints, widgets, materials, meshes, animation, Niagara, landscape, lighting, PCG, AI, gameplay abilities, characters, combat, inventory, interaction, input, networking, Sequencer, audio, data tables, save games, builds, performance and Play tests: one tool, four operations. Always in this order: "
			"(1) search with query = 2-4 plain words naming the verb and the object, e.g. 'spawn actor', 'save level'; every result row carries a one-line summary, its effect and a ready-made nextCall. "
			"(2) describe: send the chosen row's nextCall unchanged; the reply is the exact contract: parameters (name, type, required), inputSchema, a working example and, when required, consentGrant; a long family of actions lists its members instead: send the nextCall of the one you need. "
			"A first row that carries signature may skip describe: fill params from its signature and send its executeCall. "
			"(3) execute: send describe's nextCall with params filled in, using ONLY the parameter names describe listed. "
			"(4) read warnings[] on a successful reply: they name what the call left wrong (an actor sunk, floating or z-fighting; a default grid material; placeholder text), so fix those before the next step. "
			"Rules: never guess capability ids, tool names, action names or parameter names; never put action or subAction inside params; a failed call names its errorCode and message, and carries an executable nextCall wherever the gateway can name the next step: send that nextCall instead of retrying blindly. "
			"A building of several storeys with stairs between them, from any mesh (even a flat plane), is one build_environment compile_floor_plan; "
			"any other structure of parts placed from given meshes (rooms on one level, a street, rows of props) is one control_actor spawn_batch with attachTo and repeat; a sequence of capability calls is one run_script. "
			"To browse, call describe with no selector. "
			"configure only switches the server's own tool groups; it never edits."));
	Tool->SetStringField(TEXT("category"), TEXT("core"));
	Tool->SetObjectField(TEXT("inputSchema"), InputSchema);
	return Tool;
}

namespace
{
TSharedPtr<FJsonObject> GatewayAnnotations(const FString& Title, bool bReadOnly)
{
	auto Annotations = MakeShared<FJsonObject>();
	Annotations->SetStringField(TEXT("title"), Title);
	Annotations->SetBoolField(TEXT("readOnlyHint"), bReadOnly);
	// Hints say what the tool may do at worst: 'unreal' can delete assets and actors.
	Annotations->SetBoolField(TEXT("destructiveHint"), !bReadOnly);
	Annotations->SetBoolField(TEXT("idempotentHint"), bReadOnly);
	Annotations->SetBoolField(TEXT("openWorldHint"), false);
	return Annotations;
}
}

TArray<TSharedPtr<FJsonObject>> BuildRemoteGatewayToolDefinitions()
{
	const TSharedPtr<FJsonObject> Unreal = BuildUnrealGatewayToolDefinition();
	Unreal->SetStringField(TEXT("title"), TEXT("Unreal editor"));
	Unreal->SetObjectField(TEXT("annotations"), GatewayAnnotations(TEXT("Unreal editor"), false));

	const TSharedPtr<FJsonObject> Look = BuildUnrealGatewayToolDefinition();
	Look->SetStringField(TEXT("name"), UnrealLookToolName);
	Look->SetStringField(TEXT("title"), TEXT("Look in the Unreal editor"));
	Look->SetObjectField(TEXT("annotations"), GatewayAnnotations(TEXT("Look in the Unreal editor"), true));
	Look->SetStringField(TEXT("description"),
		TEXT("Read-only Unreal Engine editor access: the same search, describe and execute as the unreal tool, but execute "
			"runs only capabilities whose effect is read (find actors, read properties, list assets, inspect a level). Search "
			"and describe here, then send each read's nextCall here and each change's nextCall to the unreal tool. A change "
			"sent here is refused with READ_ONLY_TOOL and changes nothing."));
	// configure changes which tool groups are enabled: not a read.
	const TSharedPtr<FJsonObject>* Properties = nullptr;
	const TSharedPtr<FJsonObject>* Operation = nullptr;
	if (Look->GetObjectField(TEXT("inputSchema"))->TryGetObjectField(TEXT("properties"), Properties) && Properties
		&& (*Properties)->TryGetObjectField(TEXT("operation"), Operation) && Operation)
	{
		TArray<TSharedPtr<FJsonValue>> Reads;
		for (const TCHAR* Name : { TEXT("search"), TEXT("describe"), TEXT("execute") })
		{
			Reads.Add(MakeShared<FJsonValueString>(Name));
		}
		(*Operation)->SetArrayField(TEXT("enum"), Reads);
		(*Operation)->SetStringField(TEXT("description"), TEXT("search finds capabilities by plain words. describe returns one "
			"capability's exact contract, or browses one level when given no selector. execute runs one validated read."));
	}
	return { Unreal, Look };
}
