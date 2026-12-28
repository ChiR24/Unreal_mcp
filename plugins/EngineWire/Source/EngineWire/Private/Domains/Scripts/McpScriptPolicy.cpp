#include "Domains/Scripts/McpScript.h"

#include "Core/Security/McpPrequeueGate.h"
#include "Domains/Play/McpPlaySession.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "MCP/Execute/Guidance/McpWrongChoiceGuidance.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Execute/McpNativeGatewaySchemaValidation.h"
#include "MCP/Execute/Request/McpFoldVariantRules.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"
#include "Internationalization/Regex.h"
#include "Misc/PackageName.h"

// Which capabilities a script may call: asked by the check before anything runs, and again by each step for the
// capability the gateway resolved its name to.
namespace McpScript
{
FString ResolveCapability(const FString& Name)
{
    const FMcpCanonicalRecordIndex& Index = FMcpCanonicalRecordIndex::Get();
    FString Target;
    if (Index.FindById(Name))
    {
        return Name;
    }
    return Index.ResolveAlias(Name, Target) == EMcpAliasResolution::Unique && Index.FindById(Target) ? Target : FString();
}

TArray<FString> ParamNames(const TSharedPtr<FJsonObject>* Properties)
{
    TArray<FString> Names;
    if (!Properties)
    {
        return Names;
    }
    for (const auto& Property : (*Properties)->Values)
    {
        const FString Name(*Property.Key); // keyed by FString before 5.8, a shared string from 5.8
        if (Name != TEXT("action"))
        {
            Names.Add(Name);
        }
    }
    Names.Sort();
    return Names;
}

FString UnknownCapability(const FString& Name)
{
    FMcpUnknownActionGuide Guide = GatewayGuideUnknownCapability(Name, FMcpCanonicalRecordIndex::Get().GetCapabilityIds());
    McpSearchSupport::SuggestBySearch(Guide);
    FString Id, Query;
    Guide.NextCall->TryGetStringField(TEXT("capability"), Id);
    Guide.NextCall->TryGetStringField(TEXT("query"), Query);
    return Id.IsEmpty() ? FString::Printf(TEXT("%s is no capability; a search for \"%s\" finds %s."), *Name, *Query, *FString::Join(Guide.Suggestions, TEXT(", ")))
                        : FString::Printf(TEXT("%s is no capability; %s is."), *Name, *Id);
}

namespace
{
// Asks as the gate would for a direct call, whose consent a step does not carry: OutRaisedBy names the parameter that
// asks, when the capability alone does not.
bool Asks(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, FString& OutRaisedBy)
{
    FMcpPrequeueRequest Request;
    Request.CapabilityId = CapabilityId;
    Request.Payload = Params;
    const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Request);
    OutRaisedBy = Demand.ConsentRaisedBy;
    // A capability the gate cannot resolve is held to consent too: fail closed.
    return Demand.CapabilityId.IsEmpty() || !Demand.ConsentMode.Equals(TEXT("none"), ESearchCase::IgnoreCase);
}
} // namespace

bool AsksConsent(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params)
{
    FString RaisedBy;
    return Asks(CapabilityId, Params, RaisedBy);
}

FString StepRefusal(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, const TSet<FString>& Allowed, FString& OutCode)
{
    OutCode = TEXT("SCRIPT_STEP_REFUSED");
    if (CapabilityId == TEXT("system_control.run_script") || CapabilityId == TEXT("system_control.run_recipe"))
    {
        return TEXT("a script cannot run another script (a recipe runs as one).");
    }
    if (CapabilityId == TEXT("control_editor.undo"))
    {
        return TEXT("a script rolls back through the undo history, so its steps cannot move it (undo, redo, restore_point).");
    }
    OutCode = TEXT("CONSENT_NOT_LISTED");
    FString RaisedBy;
    if (Allowed.Contains(CapabilityId) || !Asks(CapabilityId, Params, RaisedBy))
    {
        return FString();
    }
    return FString::Printf(TEXT("%s asks for consent%s: list it in destructive and send the run with a consent grant, which covers the "
                                "whole list (describe with param destructive returns one)."), *CapabilityId,
                           RaisedBy.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" when it is sent %s"), *RaisedBy));
}

UObject* RunningGame()
{
    const UWorld* const World = McpHandlerUtils::GetPlayWorld();
    return World ? World->GetGameInstance() : nullptr;
}

// Somebody who tests their game ends the Play a script runs in and starts their own within seconds. Nothing told the script: the
// rest of it, in (try ...) as a rule, would move their player or open another level. Reads go on. A script whose own play was
// refused has no Play, whatever ran as it began.
FString FRunner::IntoTheirs(const FString& CapabilityId, const TSharedPtr<FJsonObject>& Params, FString& OutCode)
{
    OutCode = TEXT("PIE_ACTIVE");
    UObject* const Now = RunningGame();
    if (!Now)
    {
        return FString();
    }
    const auto WasRefused = [](const FStep& Each) { return Each.ErrorCode == TEXT("PIE_ACTIVE") && Each.Capability == TEXT("control_editor.play"); };
    const FString Theirs = McpPlaySession::TheirPlay();
    if (Theirs.IsEmpty() || (Now == OwnGame.Get() && !Steps.ContainsByPredicate(WasRefused)))
    {
        OwnGame = Now;
        return FString();
    }
    FMcpPrequeueRequest Request;
    Request.CapabilityId = CapabilityId;
    Request.Payload = Params;
    const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand(Request);
    return Demand.RequiredScope == EMcpCapabilityScope::Read && Demand.AlsoRequiredScopes.Num() == 0 ? FString()
        : Theirs + TEXT(" This script neither began in it nor started it, so it changes nothing there. Sent with options.afterPlay true, the script runs once "
            "that Play has ended.");
}

// A script of 140 steps was undone for one word on its last line, spawn's report "summary", which stood there all along.
FString WrongChoice(const FMcpCapabilityRecord& Record, const FString& Param, const TSharedPtr<FJsonValue>& Value)
{
    FMcpSchemaViolationDetail Wrong;
    Wrong.Pointer = TEXT(":") + Param;
    const TSharedPtr<FJsonObject> Schema = McpHandlerUtils::GetObjectFieldOrNull(McpHandlerUtils::GetObjectFieldOrNull(Record.InputSchema, TEXT("properties")), *Param);
    if (Schema.IsValid() && Schema->HasField(TEXT("enum")) && Value.IsValid() && Value->IsNull())
    {
        return FString::Printf(TEXT(":%s takes one of its words, in quotes (\"none\"); a bare none is null, which is no value."), *Param);
    }
    FString Word;
    const bool bOldName = Param == Record.DispatchBySelector && Value.IsValid() && Value->TryGetString(Word) && !McpChoiceOfAction(Record, Word).IsEmpty(); // the call takes it
    const bool bFits = bOldName || !Schema.IsValid() || !Value.IsValid() || Value->IsNull() || McpValidateAgainstCanonicalSchema(Value, Schema, Wrong);
    if (bFits || Wrong.Reason != EMcpSchemaViolation::Enum)
    {
        return FString();
    }
    FString Hint; // what a word that is no choice of its family may have meant, as a call made directly is told
    if (Param == Record.DispatchBySelector)
    {
        const TSharedPtr<FJsonObject> Sent = MakeShared<FJsonObject>();
        Sent->SetField(Param, Value);
        McpWrongChoiceNextCall(Record, Record.Parent, McpCapabilityPublicAction(Record), Sent, Hint);
    }
    return Wrong.Message + TEXT(". ") + Hint;
}

// The names of a step's parameters all stand in the script, so what is missing is known before the first of them runs: twice in an hour a
// second line stopped for one, after the first had changed the level.
FString Lacking(const FMcpCapabilityRecord& Record, const TSharedPtr<FJsonObject>& Sent, const TSharedPtr<FJsonObject>& Pinned)
{
    const TSharedPtr<FJsonObject> All = MakeShared<FJsonObject>(*Sent);
    All->Values.Append(Pinned->Values);
    // What is sent can imply a family's choice, as the gateway works out.
    const TArray<FString> Implied = All->HasField(Record.DispatchBySelector) ? TArray<FString>() : McpFoldSelectorCandidates(Record, All);
    if (Implied.Num() == 1)
    {
        All->SetStringField(Record.DispatchBySelector, Implied[0]);
    }
    for (const FString& Param : McpHandlerUtils::GetStringArrayField(Record.InputSchema, TEXT("required")))
    {
        if (Param != TEXT("action") && !All->HasField(Param))
        {
            TArray<FString> Choices;
            Record.DispatchByActions.GenerateKeyArray(Choices);
            return FString::Printf(TEXT("%s needs :%s%s."), *Record.Id, *Param,
                                   Param == Record.DispatchBySelector ? *(TEXT(", one of ") + FString::Join(Choices, TEXT(", "))) : TEXT(""));
        }
    }
    FString Choice;
    FMcpSchemaViolationDetail Lacks;
    const FString* const Variant = All->TryGetStringField(Record.DispatchBySelector, Choice) ? Record.DispatchByActions.Find(Choice) : nullptr;
    const bool bHasAll = !Variant || McpCheckVariantRequirements(Record, *Variant, McpApplyCanonicalSchemaDefaults(All, Record.InputSchema), Lacks);
    return bHasAll ? FString() : FString::Printf(TEXT("%s: %s."), *Record.Id, *Lacks.Message);
}

bool FRunner::ListedForNothing(const TArray<McpGraphCode::FSExpr>& Forms) const
{
    FString Why, Code; // the check with nothing listed: it also reads the branches this run did not take
    return Allowed.Num() > 0 && !bAsked && Check(Forms, TSet<FString>(), Why, Code);
}

// An import over twenty old meshes said one sentence twenty times, and took the room of what else there was to say.
void FRunner::Warn(const FString& Warning)
{
    static const FRegexPattern Asset(TEXT("/Game/[\\w/.-]*\\w"));
    static const FString Same = TEXT(" The same for: ");
    const auto Without = [](const FString& Line, FString& OutName) // Line without the first asset it names
    {
        FRegexMatcher Path(Asset, Line);
        if (!Path.FindNext())
        {
            return Line;
        }
        OutName = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Path.GetCaptureGroup(0)));
        return Line.Left(Path.GetMatchBeginning()) + Line.Mid(Path.GetMatchEnding());
    };
    FString Name;
    const FString Rest = Without(Warning, Name);
    for (FString& Line : Warnings)
    {
        FString Said = Line, First, Others;
        Line.Split(Same, &Said, &Others);
        if (Without(Said, First) != Rest)
        {
            continue;
        }
        const bool bNamed = Name == First || (TEXT(" ") + Others + TEXT(",")).Contains(TEXT(" ") + Name + TEXT(","));
        if (!bNamed && Others.Len() < 1000)
        {
            Line += (Others.IsEmpty() ? Same : FString(TEXT(", "))) + Name;
        }
        else if (!bNamed && !Others.EndsWith(TEXT(", ...")))
        {
            Line += TEXT(", ...");
        }
        return;
    }
    if (Warnings.Num() < MaxWarnings)
    {
        Warnings.Add(Warning);
    }
}
} // namespace McpScript
