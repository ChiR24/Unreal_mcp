#include "Domains/Scripts/McpScript.h"

#include "Core/Security/McpPrequeueGate.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayGuidance.h"
#include "MCP/Gateway/Search/McpSearchSupport.h"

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

bool FRunner::ListedForNothing(const TArray<McpGraphCode::FSExpr>& Forms) const
{
    FString Why, Code; // the check with nothing listed: it also reads the branches this run did not take
    return Allowed.Num() > 0 && !bAsked && Check(Forms, TSet<FString>(), Why, Code);
}
} // namespace McpScript
