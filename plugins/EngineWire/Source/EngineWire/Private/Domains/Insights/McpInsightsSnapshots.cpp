#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Insights/McpInsightsRequests.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

namespace McpInsights
{
bool HandleWriteSnapshot(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
#if MCP_HAS_TRACE_SNAPSHOTS_EXPORTED
    FString Path;
    FString Error;
    FString ErrorCode;
    if (!TryResolveTracePath(Payload, false, Path, Error, ErrorCode, TEXT("snapshotPath")))
    {
        Bridge->SendAutomationError(RequestingSocket, RequestId, Error, ErrorCode);
        return true;
    }
    // The path check lets the running trace's own file through (starting into it again only reports it running), but a
    // snapshot written there replaces the trace being recorded, overwrite or not.
    if (HasActiveTrace() && FPaths::IsSamePath(RunningTraceDestination(), Path))
    {
        Bridge->SendAutomationError(RequestingSocket, RequestId,
            FString::Printf(TEXT("%s is the file the running trace writes; a snapshot there would replace it. Choose another snapshotPath. Nothing was written."), *Path),
            TEXT("TRACE_FILE_IN_USE"));
        return true;
    }

    const bool bWritten = FTraceAuxiliary::WriteSnapshot(*Path);
    if (!bWritten)
    {
        Bridge->SendAutomationError(RequestingSocket, RequestId,
            TEXT("Failed to write trace snapshot."), TEXT("SNAPSHOT_FAILED"));
        return true;
    }

    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("status"), TEXT("snapshot_written"));
    Result->SetStringField(TEXT("snapshotPath"), Path);
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
        TEXT("Trace snapshot written."), Result);
#else
    Bridge->SendAutomationError(RequestingSocket, RequestId,
        TEXT("Trace snapshots require Unreal Engine 5.3 or newer."),
        TEXT("NOT_SUPPORTED"));
#endif
    return true;
}

bool HandleSendSnapshot(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
#if MCP_HAS_TRACE_SNAPSHOTS_EXPORTED
    FString Host;
    int32 Port = 0;
    FString Error;
    FString ErrorCode;
    if (!TryReadHostAndPort(Payload, false, Host, Port, Error, ErrorCode))
    {
        Bridge->SendAutomationError(RequestingSocket, RequestId, Error, ErrorCode);
        return true;
    }

    const bool bSent = FTraceAuxiliary::SendSnapshot(*Host, Port);
    if (!bSent)
    {
        Bridge->SendAutomationError(RequestingSocket, RequestId,
            TEXT("Failed to send trace snapshot."), TEXT("SNAPSHOT_SEND_FAILED"));
        return true;
    }

    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("status"), TEXT("snapshot_sent"));
    Result->SetStringField(TEXT("host"), Host);
    Result->SetNumberField(TEXT("port"), Port);
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
        TEXT("Trace snapshot sent."), Result);
#else
    Bridge->SendAutomationError(RequestingSocket, RequestId,
        TEXT("Trace snapshots require Unreal Engine 5.3 or newer."),
        TEXT("NOT_SUPPORTED"));
#endif
    return true;
}
}
