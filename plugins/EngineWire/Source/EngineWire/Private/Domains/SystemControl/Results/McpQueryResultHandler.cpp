// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/Results/McpQueryResultHandler.h"

#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/Results/McpResultQuery.h"

namespace McpQueryResult
{
bool Handle(UEngineWireSubsystem& Subsystem, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const double Began = FPlatformTime::Seconds();
    FString Handle, AgainstHandle;
    if (!Payload->TryGetStringField(TEXT("handle"), Handle) || Handle.IsEmpty())
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("handle required: the page.handle of a reply whose list was too large to send whole."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // Results are kept under the call's owner, as the gateway keeps them (FMcpPageOwner): an app signed in from outside
    // finds its own, and the same token sent through this machine's door is another caller.
    const FMcpCapabilityPrincipal* Principal = McpCapabilityPrincipal::ActiveRequestPrincipal();
    const FString Who = Principal ? McpCapabilityPrincipal::CallOwner(*Principal) : FString();
    FString Code;
    const TSharedPtr<const McpResultTables::FTable> Table = McpResultTables::Find(Handle, Who, Code);
    TSharedPtr<const McpResultTables::FTable> Against;
    const TSharedPtr<FJsonObject>* Diff = nullptr;
    if (Table.IsValid() && Payload->TryGetObjectField(TEXT("diff"), Diff) && (*Diff)->TryGetStringField(TEXT("against"), AgainstHandle))
    {
        Against = McpResultTables::Find(AgainstHandle, Who, Code);
    }
    if (!Table.IsValid() || (!AgainstHandle.IsEmpty() && !Against.IsValid()))
    {
        const FString Which = Table.IsValid() ? AgainstHandle : Handle;
        Subsystem.SendAutomationError(Socket, RequestId, Code == TEXT("RESULT_HANDLE_FORBIDDEN")
            ? FString::Printf(TEXT("Result %s was kept for another caller."), *Which)
            : FString::Printf(TEXT("No result is kept under %s: results are kept %.0f minutes after their last use, within a memory budget. Run the call again for a new handle."),
                              *Which, McpResultTables::KeepSeconds / 60.0), Code);
        return true;
    }
    McpResultQuery::FQuery Query;
    FString Error;
    if (!McpResultQuery::Parse(Payload, Query, Error))
    {
        Subsystem.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_QUERY"));
        return true;
    }
    if (!Query.DiffKey.IsEmpty() && !Against.IsValid())
    {
        Subsystem.SendAutomationError(Socket, RequestId, TEXT("diff needs against: the handle of the result to compare with."), TEXT("INVALID_QUERY"));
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
