#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Insights/McpInsightsRequests.h"
#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Domains/Insights/Triage/McpTriage.h"
#include "Domains/Log/McpLogReaders.h"

bool UEngineWireSubsystem::HandleInsightsAction(
    const FString& RequestId,
    const FString& Action,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    // Reached only through system_control's manage_insights route, with a valid payload.
    const FString SubAction = McpInsights::NormalizeSubAction(Payload);
    // A trace records the whole editor while it runs (and send_snapshot sends it to any host), crash triage reads the
    // crash reports and the project's log files: none of it is a caller's own (McpLogReaders).
    FString Refusal;
    if (McpLogReaders::RefuseWholeEditorRecord(SubAction == TEXT("analyze_crashes")
            ? TEXT("Crash reports and the project's log files record") : TEXT("An Unreal Insights trace records"), Refusal))
    {
        SendAutomationError(RequestingSocket, RequestId, Refusal, TEXT("PATH_NOT_PERMITTED"));
        return true;
    }
    if (SubAction == TEXT("start_session"))
    {
        return McpInsights::HandleStartSession(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("stop_session"))
    {
        return McpInsights::HandleStopSession(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("pause_session"))
    {
        return McpInsights::HandlePauseSession(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("resume_session"))
    {
        return McpInsights::HandleResumeSession(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("get_trace_status"))
    {
        return McpInsights::HandleGetTraceStatus(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("write_snapshot"))
    {
        return McpInsights::HandleWriteSnapshot(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("send_snapshot"))
    {
        return McpInsights::HandleSendSnapshot(this, RequestId, Payload,
            RequestingSocket);
    }
    if (SubAction == TEXT("analyze_trace"))
    {
        return McpInsights::HandleAnalyzeTrace(this, RequestId, Payload,
            RequestingSocket);
    }

    if (SubAction == TEXT("analyze_crashes"))
    {
        return McpTriage::HandleAnalyzeCrashes(this, RequestId, Payload, RequestingSocket);
    }

    SendAutomationError(RequestingSocket, RequestId, TEXT("Unknown subAction."),
        TEXT("INVALID_SUBACTION"));
    return true;
}
