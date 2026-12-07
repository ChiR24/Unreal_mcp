#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Insights/McpInsightsRequests.h"
#include "Domains/Insights/Triage/McpTriage.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "EngineWireSubsystem.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace McpInsights
{
void AnswerAnalyzeTrace(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                        const FString& Path, const TSharedPtr<FJsonObject>& Analysis, const FString& AnalysisError, bool bAnalyzed);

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

    // The trace's frames and game thread timers (McpTriage). TraceServices analyses the file on its own thread, which
    // took seconds of the editor's time when waited for here; the analyzers plugins add must be made on the game thread,
    // so it is started here and read once complete, on a later tick. The file's metadata alone when it cannot be read.
    FString StartError;
    const TSharedPtr<const TraceServices::IAnalysisSession> Session = McpTriage::StartTraceAnalysis(Path, StartError);
    if (!Session)
    {
        AnswerAnalyzeTrace(Bridge, RequestId, RequestingSocket, Path, MakeShared<FJsonObject>(), StartError, false);
        return true;
    }
    const TWeakObjectPtr<UEngineWireSubsystem> Owner(Bridge);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Owner, RequestId, RequestingSocket, Path, Payload, Session](float)
    {
        UEngineWireSubsystem* Self = Owner.Get();
        if (Self && !Session->IsAnalysisComplete())
        {
            return true;
        }
        if (Self)
        {
            Self->RunLatentReply(RequestId, TEXT("system_control analyze_trace"), [Self, RequestId, RequestingSocket, Path, Payload, Session]()
            {
                const TSharedPtr<FJsonObject> Analysis = MakeShared<FJsonObject>();
                FString AnalysisError;
                const bool bAnalyzed = McpTriage::ReadTraceAnalysis(*Session, Payload, Analysis, AnalysisError);
                AnswerAnalyzeTrace(Self, RequestId, RequestingSocket, Path, Analysis, AnalysisError, bAnalyzed);
            });
        }
        return false;
    }), 0.05f);
    return true;
}

void AnswerAnalyzeTrace(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                        const FString& Path, const TSharedPtr<FJsonObject>& Analysis, const FString& AnalysisError, bool bAnalyzed)
{
    const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
    TSharedPtr<FJsonObject> Result =
        McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("status"), TEXT("analyzed"));
    Result->Values.Append(Analysis->Values);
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
}
}
