// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Results/McpQueryResultHandler.h"

#include "Core/Security/McpPrequeueGate.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/Results/McpResultQuery.h"
#include "Misc/App.h"

namespace McpQueryResult
{
namespace
{
// The caller as it is now, judged again for the call that made Table: its capability's scope, this project, and the
// paths its params name. A result outlives its call, so a caller a settings change has held to fewer scopes, other
// projects or narrower paths since reads none of what that call would no longer return it (as a page cursor is judged
// again in McpNativeTransportGatewayExecute.cpp). Empty when it may; else why not.
FString NoLongerPermitted(const FMcpCapabilityPrincipal& Principal, const McpResultTables::FTable& Table)
{
    const TSharedPtr<FJsonObject>* Params = nullptr;
    FMcpPrequeueRequest Request;
    Request.Principal = &Principal;
    Request.CapabilityId = Table.CapabilityId;
    Request.Payload = Table.Call.IsValid() && Table.Call->TryGetObjectField(TEXT("params"), Params) && Params ? *Params : MakeShared<FJsonObject>();
    FMcpAuthorizationDecision Decision = McpCapabilityAuthorization::CheckScope(Principal, McpPrequeueGate::ResolveDemand(Request));
    if (Decision.bAllowed)
    {
        Decision = McpCapabilityAuthorization::CheckProject(Principal, FApp::GetProjectName());
    }
    if (Decision.bAllowed)
    {
        Decision = McpCapabilityAuthorization::CheckPaths(Principal,
            McpCapabilityAuthorization::CollectPayloadPaths(Request.Payload, Principal.IsPathRestricted()).Paths);
    }
    return Decision.bAllowed ? FString() : FString::Printf(TEXT("%s (%s)"), *Decision.Message, *Decision.ErrorCode);
}

// The table under Handle for this caller, or null once the refusal is sent: gone (RESULT_HANDLE_EXPIRED), another
// caller's, or made by a call this caller may no longer make (RESULT_HANDLE_FORBIDDEN).
TSharedPtr<const McpResultTables::FTable> Open(UEngineWireSubsystem& Subsystem, const FString& RequestId, const FString& Handle,
                                               const FMcpCapabilityPrincipal* Principal, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // Results are kept under the call's owner, as the gateway keeps them (FMcpPageOwner): an app signed in from outside
    // finds its own, and the same token sent through this machine's door is another caller.
    FString Code;
    const TSharedPtr<const McpResultTables::FTable> Table =
        Principal ? McpResultTables::Find(Handle, McpCapabilityPrincipal::CallOwner(*Principal), Code) : nullptr;
    const FString Why = Table.IsValid() ? NoLongerPermitted(*Principal, *Table) : FString();
    if (Table.IsValid() && Why.IsEmpty())
    {
        return Table;
    }
    if (!Principal || Code == TEXT("RESULT_HANDLE_FORBIDDEN"))
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Result %s was kept for another caller."), *Handle), TEXT("RESULT_HANDLE_FORBIDDEN"));
    }
    else if (!Why.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Result %s was made by %s, which this caller may no longer call: %s."),
                                                                         *Handle, *Table->CapabilityId, *Why), TEXT("RESULT_HANDLE_FORBIDDEN"));
    }
    else
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No result is kept under %s: results are kept %.0f minutes after their last use, within a memory budget. Run the call again for a new handle."),
                                                                         *Handle, McpResultTables::KeepSeconds / 60.0), Code);
    }
    return nullptr;
}
} // namespace

bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    FString Handle;
    if (!Payload->TryGetStringField(TEXT("handle"), Handle) || Handle.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("handle required: the page.handle of a reply whose list was too large to send whole."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // mcp-cap: input (a longer handle is refused, as the schema's maxLength refuses it through /mcp)
    if (Handle.Len() > McpResultQuery::MaxHandleChars)
    {
        Subsystem.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("handle holds %d characters; a handle has at most %d."), Handle.Len(), McpResultQuery::MaxHandleChars), TEXT("OUT_OF_RANGE"));
        return true;
    }
    // The whole query is read before any kept result is touched (a lookup restarts its keep time).
    McpResultQuery::FQuery Query;
    FString Error, Code;
    if (!McpResultQuery::Parse(Payload, Query, Error, &Code))
    {
        Subsystem.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    const FMcpCapabilityPrincipal* Principal = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const TSharedPtr<const McpResultTables::FTable> Table = Open(Subsystem, RequestId, Handle, Principal, Socket);
    const TSharedPtr<const McpResultTables::FTable> Against =
        Table.IsValid() && !Query.DiffAgainst.IsEmpty() ? Open(Subsystem, RequestId, Query.DiffAgainst, Principal, Socket) : nullptr;
    if (!Table.IsValid() || (!Query.DiffAgainst.IsEmpty() && !Against.IsValid()))
    {
        return true;
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("handle"), Handle);
    Out->SetStringField(TEXT("capability"), Table->CapabilityId);
    Out->SetStringField(TEXT("field"), Table->Field);
    Out->SetNumberField(TEXT("total"), Table->Rows.Num());
    Out->SetArrayField(TEXT("schema"), McpResultTables::SchemaJson(Table->Columns));
    if (!McpResultQuery::Run(Query, *Table, Against.Get(), Out, Error))
    {
        Subsystem.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_QUERY"));
        return true;
    }
    // What the result reflects: the editor state it was made in, and what has changed since.
    TArray<FString> Changed = McpResultTables::ChangedSince(*Table);
    if (Against.IsValid())
    {
        for (const FString& State : McpResultTables::ChangedSince(*Against)) Changed.AddUnique(State);
    }
    TArray<TSharedPtr<FJsonValue>> ChangedJson;
    for (const FString& State : Changed) ChangedJson.Add(MakeShared<FJsonValueString>(State));
    Out->SetBoolField(TEXT("stale"), Changed.Num() > 0);
    Out->SetArrayField(TEXT("changedSince"), ChangedJson);
    Out->SetStringField(TEXT("madeAt"), Table->Made.ToIso8601());
    Out->SetNumberField(TEXT("queryMs"), (FPlatformTime::Seconds() - Began) * 1000.0);
    const double Matched = Out->GetNumberField(TEXT("matched"));
    const FString Message = Against.IsValid()
        ? FString::Printf(TEXT("Compared %d rows with %d by %s."), Table->Rows.Num(), Against->Rows.Num(), *Query.DiffKey)
        : FString::Printf(TEXT("%.0f of %d rows match."), Matched, Table->Rows.Num());
    Subsystem.SendAutomationResponse(Socket, RequestId, true, Changed.Num() > 0 ? Message + TEXT(" The editor changed since the result was made (changedSince).") : Message, Out);
    return true;
}
} // namespace McpQueryResult
