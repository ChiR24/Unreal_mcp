// McpNativeGatewayCatalog.cpp — see header. The availability execute gate came out of McpNativeGatewayValidation.cpp,
// and the views out of the search and describe files, so each stays under the plugin's 250 pure-line ceiling.
#include "MCP/Gateway/McpNativeGatewayCatalog.h"
#include "Core/Compatibility/McpCompiledFeatures.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/Reflect/McpEngineRoles.h"
#include "Editor.h"
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/McpNativeGatewaySearch.h"
#include "Modules/ModuleManager.h"
#include "McpActionPack.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

namespace
{
bool AllowsEditState(const TArray<TSharedPtr<FJsonValue>>& States, TArray<FString>& OutNames)
{
	bool bAllowsEdit = false;
	for (const TSharedPtr<FJsonValue>& State : States)
	{
		const FString Name = State.IsValid() ? State->AsString() : FString();
		bAllowsEdit |= Name.Equals(TEXT("edit"), ESearchCase::IgnoreCase);
		OutNames.Add(Name);
	}
	return bAllowsEdit;
}

bool AllowsPlayState(const TArray<TSharedPtr<FJsonValue>>& States)
{
	for (const TSharedPtr<FJsonValue>& State : States)
	{
		const FString Name = State.IsValid() ? State->AsString() : FString();
		if (Name.Equals(TEXT("pie"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("simulate"), ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return false;
}
}

FString McpMissingEngineRole(const FMcpCapabilityRecord& Record, FString* OutWhy)
{
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	if (Record.Availability.IsValid() && Record.Availability->TryGetArrayField(TEXT("roles"), Listed) && Listed)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Listed)
		{
			const FString Name = Value.IsValid() ? Value->AsString() : FString();
			if (Name.IsEmpty() || !McpEngineRoles::IsKnownResolved(FName(*Name), OutWhy))
			{
				return Name.IsEmpty() ? FString(TEXT("(unnamed)")) : Name; // fail closed on a malformed entry
			}
		}
	}
	return FString();
}

FString McpMissingCompiledFeature(const FMcpCapabilityRecord& Record)
{
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	if (Record.Availability.IsValid() && Record.Availability->TryGetArrayField(TEXT("compiled"), Listed) && Listed)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Listed)
		{
			const FString Name = Value.IsValid() ? Value->AsString() : FString();
			if (!McpCompiledFeatures::Has(Name))
			{
				return Name.IsEmpty() ? FString(TEXT("(unnamed)")) : Name; // fail closed on a malformed entry
			}
		}
	}
	return FString();
}

bool McpRunsOnThisEngine(const FMcpCapabilityRecord& Record)
{
	if (!McpSwitchedOff(Record).IsEmpty()) return false;
	if (!FMcpActionPack::MissingAdapter(Record.Id).IsEmpty()) return false;
	return McpMissingCompiledFeature(Record).IsEmpty() && McpMissingEngineRole(Record).IsEmpty();
}

bool McpCheckAvailabilityGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage)
{
	return McpCheckBuildGate(Record, OutCode, OutMessage) && McpCheckEditorStateGate(Record, OutCode, OutMessage);
}

bool McpCheckBuildGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage)
{
	// An opt-in integration a person has not turned on is not part of EngineWire.
	const FString Off = McpSwitchedOff(Record);
	if (!Off.IsEmpty())
	{
		OutCode = TEXT("SWITCHED_OFF");
		OutMessage = FString::Printf(TEXT("'%s' belongs to the %s integration, which is off in this project. %s"),
			*Record.Id, *Off, *McpCapabilitySwitches::HowToTurnOn(Off));
		return false;
	}
	// A handler compiled out of this build would only answer that it cannot run here.
	const FString Missing = McpMissingCompiledFeature(Record);
	if (!Missing.IsEmpty())
	{
		OutCode = TEXT("FEATURE_UNAVAILABLE");
		OutMessage = FString::Printf(TEXT("'%s' needs %s, which this build of EngineWire left out: this engine (or its "
			"package) lacks what it is built on."), *Record.Id, *Missing);
		return false;
	}
	// A handler that reaches the engine by reflection needs what plays each of its roles on this engine.
	FString RoleWhy;
	const FString Role = McpMissingEngineRole(Record, &RoleWhy);
	if (!Role.IsEmpty())
	{
		OutCode = TEXT("FEATURE_UNAVAILABLE");
		OutMessage = FString::Printf(TEXT("'%s' reaches the engine role %s, which nothing plays on this engine (%s). "
			"inspect describe_engine_roles lists every role and what was searched."), *Record.Id, *Role, *RoleWhy);
		return false;
	}
	return true;
}

bool McpCheckEditorStateGate(const FMcpCapabilityRecord& Record, FString& OutCode, FString& OutMessage, const FString& Caller, const FString& Client)
{
	// While Live Coding compiles, the engine marks no package dirty (MarkPackageDirty skips while a reload is active):
	// moves, spawns and mesh swaps made then read "nothing unsaved", save_all wrote nothing, and a level load dropped them.
	if (IsReloadActive() && !Record.Effect.Equals(TEXT("read"), ESearchCase::IgnoreCase))
	{
		OutCode = TEXT("LIVE_CODING_ACTIVE");
		OutMessage = FString::Printf(TEXT("'%s' changes the editor, and a Live Coding compile is running: until it ends the engine "
			"marks nothing unsaved, so the change would be lost. Call again once the log says \"Live coding succeeded\"."), *Record.Id);
		return false;
	}
	// Editor-state gate: a capability whose editorStates exclude
	// "edit" needs a running world; refuse it up front in plain edit mode
	// instead of failing deep in a handler.
	const TArray<TSharedPtr<FJsonValue>>* States = nullptr;
	if (!Record.Availability.IsValid() ||
		!Record.Availability->TryGetArrayField(TEXT("editorStates"), States) || !States || States->Num() == 0)
	{
		return true;
	}
	TArray<FString> Names;
	const bool bAllowsEdit = AllowsEditState(*States, Names);
	const bool bPlaying = McpHandlerUtils::IsPlaySessionRunning();
	// The other direction: a change whose record declares no play state is refused while Play runs, as its contract
	// says, instead of landing on assets the running game is using. Reads stay open during Play.
	if (bPlaying && !Record.Effect.Equals(TEXT("read"), ESearchCase::IgnoreCase) && !AllowsPlayState(*States))
	{
		OutCode = TEXT("EDITOR_STATE_MISMATCH");
		// A script or an editor tool is sent during Play to read a value of the running game, which the reads take.
		const bool bMayRead = Record.Id == TEXT("system_control.execute_python") || Record.Id.StartsWith(TEXT("control_editor.call_editor_tool"));
		OutMessage = FString::Printf(
			TEXT("'%s' changes the editor and runs only outside Play In Editor (editor states: %s); call again once Play "
				"has ended, or send it with options.afterPlay true: it then waits and runs by itself the moment Play ends. %s%s"),
			*Record.Id, *FString::Join(Names, TEXT(", ")), *McpPlaySession::WhosePlay(Caller, Client),
			bMayRead ? TEXT(" To read the running game now: inspect get_property (one value), control_actor sample_motion (values "
				"over time) or manage_gas get_live_gas_state (attributes, tags and effects).") : TEXT(""));
		return false;
	}
	if (bAllowsEdit || bPlaying)
	{
		return true;
	}
	OutCode = TEXT("EDITOR_STATE_MISMATCH");
	OutMessage = FString::Printf(
		TEXT("'%s' needs a running world (editor states: %s); start Play In Editor (control_editor play) first."),
		*Record.Id, *FString::Join(Names, TEXT(", ")));
	return false;
}

bool McpIsAboutThisPlay(const FMcpCapabilityRecord& Record, const FString& DispatchTarget)
{
	const TArray<TSharedPtr<FJsonValue>>* States = nullptr;
	TArray<FString> Names;
	const bool bStates = Record.Availability.IsValid() && Record.Availability->TryGetArrayField(TEXT("editorStates"), States) && States && States->Num() > 0;
	return (bStates && !AllowsEditState(*States, Names)) || (Record.Id == TEXT("control_editor.play") && DispatchTarget != TEXT("play"));
}

TSharedPtr<FJsonObject> McpCapabilityAvailabilityView(const FMcpCapabilityRecord& Record, bool bEnabled)
{
	auto View = MakeShared<FJsonObject>();
	const FString Missing = McpMissingCompiledFeature(Record);
	FString RoleWhy;
	const FString Role = McpMissingEngineRole(Record, &RoleWhy);
	const FString Off = McpSwitchedOff(Record);
	const FString Adapter = FMcpActionPack::MissingAdapter(Record.Id);
	const bool bRunsHere = Missing.IsEmpty() && Role.IsEmpty() && Adapter.IsEmpty();
	View->SetStringField(TEXT("status"), !bEnabled ? TEXT("disabled") : !Off.IsEmpty() ? TEXT("switched_off")
		: bRunsHere ? TEXT("available") : TEXT("unavailable"));
	TArray<FString> Reasons;
	if (!bEnabled) Reasons.Add(TEXT("parent_tool_disabled"));
	if (!Off.IsEmpty())
	{
		Reasons.Add(TEXT("switched_off"));
		View->SetStringField(TEXT("switchedOff"), Off);
		View->SetStringField(TEXT("howToTurnOn"), McpCapabilitySwitches::HowToTurnOn(Off));
	}
	if (!Missing.IsEmpty()) Reasons.Add(TEXT("not_compiled"));
	else if (!Role.IsEmpty()) Reasons.Add(TEXT("engine_role"));
	if (!Adapter.IsEmpty()) Reasons.Add(TEXT("missing_adapter"));
	if (!Adapter.IsEmpty()) View->SetStringField(TEXT("missingAdapter"), Adapter);
	View->SetArrayField(TEXT("reasons"), McpHandlerUtils::ToJsonStringArray(Reasons));
	if (!Missing.IsEmpty()) View->SetStringField(TEXT("missingFeature"), Missing);
	if (Missing.IsEmpty() && !Role.IsEmpty())
	{
		View->SetStringField(TEXT("missingRole"), Role);
		View->SetStringField(TEXT("missingRoleWhy"), RoleWhy);
	}
	// Declared requirements are data, not decided here: discovery has no live editor state to probe.
	const TCHAR* const Declared[] = {TEXT("requiredPlugins"), TEXT("editorStates"), TEXT("compiled"), TEXT("roles"), TEXT("switches")};
	for (const TCHAR* Field : Declared)
	{
		TArray<FString> Values;
		const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
		if (Record.Availability.IsValid() && Record.Availability->TryGetArrayField(Field, Listed) && Listed)
		{
			for (const TSharedPtr<FJsonValue>& Value : *Listed)
			{
				if (Value.IsValid() && Value->Type == EJson::String) Values.Add(Value->AsString());
			}
		}
		Values.Sort([](const FString& L, const FString& R) { return L.Compare(R, ESearchCase::CaseSensitive) < 0; });
		// Most records need no compiled feature and no engine role: an empty list there was bytes on every search row.
		const bool bOptional = FCString::Strcmp(Field, TEXT("compiled")) == 0 || FCString::Strcmp(Field, TEXT("roles")) == 0 ||
			FCString::Strcmp(Field, TEXT("switches")) == 0;
		if (Values.Num() > 0 || !bOptional) View->SetArrayField(Field, McpHandlerUtils::ToJsonStringArray(Values));
	}
	return View;
}

FString McpOneLineSummary(const FString& Summary, int32 Most)
{
	int32 End = INDEX_NONE; // of a sentence: a ". " that ends one, not one inside an abbreviation (e.g., i.e., etc.)
	const auto Abbreviates = [](const FString& Word) { return Word.EndsWith(TEXT("e.g")) || Word.EndsWith(TEXT("i.e")) || Word.EndsWith(TEXT("etc")) || Word.EndsWith(TEXT(" vs")); };
	for (int32 At = Summary.Find(TEXT(". ")); At != INDEX_NONE && (End == INDEX_NONE || At < Most); At = Summary.Find(TEXT(". "), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 2))
		if (!Abbreviates(Summary.Left(At).Right(4))) End = At;
	return End == INDEX_NONE || Summary.Len() <= Most ? Summary : Summary.Left(End + 1);
}

// A search row says what a model needs to choose: the capability, a one-line summary, its effect and how to go on.
// The rest describe answers: its tool and action, domain, family and intent (124 of the 129 calls that followed a row in
// a week named it by capability), the output contract, the policy, the declared requirements. So a row carries runnable
// and the availability block only when the capability does not run here, and the policy only when the call needs a grant.
TSharedPtr<FJsonObject> McpSearchRow(const FMcpCapabilityRecord& Record, bool bEnabled)
{
	auto Row = MakeShared<FJsonObject>();
	Row->SetStringField(TEXT("capability"), Record.Id);
	Row->SetStringField(TEXT("summary"), McpOneLineSummary(Record.Summary));
	Row->SetStringField(TEXT("effect"), Record.Effect);
	if (!bEnabled || !McpRunsOnThisEngine(Record))
	{
		Row->SetBoolField(TEXT("runnable"), false);
		Row->SetObjectField(TEXT("availability"), McpCapabilityAvailabilityView(Record, bEnabled));
	}
	FString Consent;
	if (Record.Policy.IsValid() && Record.Policy->TryGetStringField(TEXT("consent"), Consent) && !Consent.Equals(TEXT("none"), ESearchCase::IgnoreCase))
	{
		Row->SetObjectField(TEXT("policy"), Record.Policy);
	}
	TSharedPtr<FJsonObject> Next;
	if (bEnabled)
	{
		Next = GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString());
		Next->SetStringField(TEXT("capability"), Record.Id);
	}
	else
	{
		Next = GatewayEnableToolNextCall(Record.Parent);
	}
	Row->SetObjectField(TEXT("nextCall"), Next);
	return Row;
}

void McpSearchEmptyAdvice(FJsonObject& Out, const FString& Query)
{
	// An empty page is where a caller starts inventing names: say what to change and hand over the one call that always works.
	Out.SetStringField(TEXT("message"), Query.IsEmpty()
		? FString(TEXT("No capability matches these filters. Remove a filter, or call describe with no selector to browse domains."))
		: FString::Printf(TEXT("No capability matched '%s'. Use 2-4 plain words naming the verb and the object (e.g. 'spawn actor'), drop any filter, or call describe with no selector to browse domains. Game logic no capability makes in one call is built as a Blueprint graph: search 'blueprint logic'."), *Query));
	Out.SetObjectField(TEXT("nextCall"), GatewayBuildNextCall(TEXT("describe"), FString(), FString(), FString()));
}

TSharedPtr<FJsonObject> McpSearchFilters(const FMcpDiscoveryQuery& Input)
{
	auto Filters = MakeShared<FJsonObject>();
	if (Input.bHasDomain) Filters->SetStringField(TEXT("domain"), Input.Domain);
	if (Input.bHasFamily) Filters->SetStringField(TEXT("family"), Input.Family);
	if (Input.bHasTool) Filters->SetStringField(TEXT("tool"), Input.Tool);
	if (Input.bHasAction) Filters->SetStringField(TEXT("action"), Input.Action);
	if (Input.bHasCapability) Filters->SetStringField(TEXT("capability"), Input.Capability);
	if (Input.bHasEffect) Filters->SetStringField(TEXT("effect"), Input.Effect);
	if (Input.bHasIntent) Filters->SetStringField(TEXT("intent"), Input.Intent);
	return Filters;
}
