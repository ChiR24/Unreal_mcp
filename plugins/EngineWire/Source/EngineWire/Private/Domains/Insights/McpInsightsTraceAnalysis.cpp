#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Insights/McpInsightsRequests.h"
#include "Domains/Insights/Triage/McpTriage.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "EngineWireSubsystem.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"

namespace McpInsights
{
bool HandleAnalyzeTrace(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
{
    FString Path;
    FString Error;
    FString ErrorCode;
    if (!TryResolveTracePath(Payload, true, Path, Error, ErrorCode))
    {
        TSharedPtr<FJsonObject> Result =
            McpHandlerUtils::CreateResultObject();
        Result->SetBoolField(TEXT("exists"), false);
        Result->SetStringField(TEXT("path"), Path);
        Result->SetStringField(TEXT("analysisScope"),
            TEXT("local_file_metadata"));
        Bridge->SendAutomationResponse(RequestingSocket, RequestId, false,
            Error, Result, ErrorCode);
        return true;
    }

    const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("status"), TEXT("analyzed"));
    // The trace's frames and game thread timers (McpTriage); the file's metadata alone when TraceServices cannot read it.
    FString AnalysisError;
    const bool bAnalyzed = McpTriage::AnalyzeTrace(Path, Payload, Result, AnalysisError);
    Result->SetStringField(TEXT("analysisScope"), bAnalyzed ? TEXT("trace_analysis") : TEXT("local_file_metadata"));
    if (!bAnalyzed)
    {
        Result->SetStringField(TEXT("analysisError"), AnalysisError);
    }
    Result->SetStringField(TEXT("path"), Path);
    Result->SetBoolField(TEXT("exists"), Stat.bIsValid);
    Result->SetNumberField(TEXT("sizeBytes"), static_cast<double>(Stat.FileSize));
    Result->SetStringField(TEXT("modifiedUtc"),
        Stat.ModificationTime.ToString(TEXT("%Y-%m-%dT%H:%M:%SZ")));

    Bridge->SendAutomationResponse(RequestingSocket, RequestId, true,
        bAnalyzed ? TEXT("Trace analyzed: game frames, hitches and game thread timers.") : TEXT("Trace file metadata read; the trace itself could not be analysed."), Result);
    return true;
}
}
