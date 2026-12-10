#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Insights/McpInsightsRequests.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Dom/JsonObject.h"
#include "EngineWireSubsystem.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

namespace McpInsights
{
bool HandleStopSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    // Stop also answers false for a trace whose stop is still closing; that trace is stopping, not absent.
#if MCP_HAS_TRACE_CONNECTION_QUERY
    const bool bWasConnected = FTraceAuxiliary::IsConnected();
#else
    const bool bWasConnected = false;
#endif
    const bool bStopRequested = FTraceAuxiliary::Stop();
    if (!bStopRequested && !bWasConnected)
    {
        Result->SetStringField(TEXT("status"), TEXT("not_active"));
        AddTraceStatus(Result);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
            TEXT("Trace session was not active."), Result);
        return true;
    }
    // The writer closes a few of its updates after Stop: answering at once left the trace connected for the next call,
    // which then refused a capture as TRACE_ALREADY_ACTIVE or read the closing trace as already started. Answer
    // stopped only once it is closed.
    const bool bClosed = WaitForTraceClose(2.0);
    Result->SetStringField(TEXT("status"), bClosed ? TEXT("stopped") : TEXT("stopping"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, bClosed,
        bClosed ? TEXT("Trace session stopped.") : TEXT("Trace stop requested, but the trace was still connected 2 s later."),
        Result, bClosed ? FString() : TEXT("TRACE_STOP_PENDING"));
    return true;
}

bool HandlePauseSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
#if MCP_HAS_TRACE_PAUSE
    if (!HasActiveTrace())
    {
        Result->SetStringField(TEXT("status"), TEXT("not_active"));
        AddTraceStatus(Result);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, false,
            TEXT("Trace session was not active."), Result, TEXT("TRACE_PAUSE_FAILED"));
        return true;
    }
    const bool bWasPaused = FTraceAuxiliary::IsPaused();
    FTraceAuxiliary::Pause();
    const bool bPaused = FTraceAuxiliary::IsPaused();
    Result->SetStringField(TEXT("status"),
        bPaused ? (bWasPaused ? TEXT("already_paused") : TEXT("paused")) :
                  TEXT("not_active"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, bPaused,
        bPaused ? TEXT("Trace session paused.") :
                  TEXT("Trace session was not active."),
        Result, bPaused ? FString() : TEXT("TRACE_PAUSE_FAILED"));
#else
    const bool bPauseRequested = FTraceAuxiliary::Pause();
    Result->SetStringField(TEXT("status"), TEXT("pause_requested"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, bPauseRequested,
        TEXT("Trace pause requested."), Result,
        bPauseRequested ? FString() : TEXT("TRACE_PAUSE_FAILED"));
#endif
    return true;
}

bool HandleResumeSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
#if MCP_HAS_TRACE_PAUSE
    if (!HasActiveTrace())
    {
        Result->SetStringField(TEXT("status"), TEXT("not_active"));
        AddTraceStatus(Result);
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, false,
            TEXT("Trace session was not active."), Result, TEXT("TRACE_RESUME_FAILED"));
        return true;
    }
    const bool bWasPaused = FTraceAuxiliary::IsPaused();
    if (bWasPaused)
    {
        FTraceAuxiliary::Resume();
    }
    const bool bResumed = bWasPaused && !FTraceAuxiliary::IsPaused();
    Result->SetStringField(TEXT("status"), bResumed ? TEXT("resumed") : TEXT("not_paused"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, bResumed,
        bResumed ? TEXT("Trace session resumed.") : TEXT("Trace session was not paused."),
        Result, bResumed ? FString() : TEXT("TRACE_RESUME_FAILED"));
#else
    const bool bResumeRequested = FTraceAuxiliary::Resume();
    Result->SetStringField(TEXT("status"), TEXT("resume_requested"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, bResumeRequested,
        TEXT("Trace resume requested."), Result,
        bResumeRequested ? FString() : TEXT("TRACE_RESUME_FAILED"));
#endif
    return true;
}

bool HandleGetTraceStatus(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("status"), TEXT("queried"));
    AddTraceStatus(Result);
    Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
        TEXT("Trace status queried."), Result);
    return true;
}
}
