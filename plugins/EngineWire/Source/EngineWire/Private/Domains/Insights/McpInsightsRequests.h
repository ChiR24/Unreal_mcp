#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;

namespace McpInsights
{
enum class ETraceStartMode : uint8
{
    File,
    Network
};

struct FTraceStartRequest
{
    ETraceStartMode Mode = ETraceStartMode::File;
    FString Channels;
    FString OutputPath;
    FString Host = TEXT("localhost");
    int32 Port = 0;
    bool bOverwrite = false;
};

// The payload's subAction (or action), lower-cased, with start_unreal_insights/capture_insights_trace -> start_session.
FString NormalizeSubAction(const TSharedPtr<FJsonObject>& Payload);
// FTraceAuxiliary::Stop, asked again (up to TimeoutSeconds) while a trace just started is still connecting: it refuses a
// stop until then.
bool RequestTraceStop(double TimeoutSeconds);
// Waits, up to TimeoutSeconds, for a stopped trace's writer to close; false when it is still connected then.
bool WaitForTraceClose(double TimeoutSeconds);
// Whether a trace consumer is connected, after waiting out a stop still closing (always false before 5.3, which cannot tell).
bool HasActiveTrace();
/** The file or host the running trace writes to, full and normalized; empty where the engine does not say. */
FString RunningTraceDestination();
void AddTraceStatus(TSharedPtr<FJsonObject>& Result);
FString StartModeToString(ETraceStartMode Mode);
bool TryReadChannels(
    const TSharedPtr<FJsonObject>& Payload,
    FString& OutChannels,
    FString& OutError);
bool TryResolveTracePath(
    const TSharedPtr<FJsonObject>& Payload,
    bool bRequireExistingFile,
    FString& OutPath,
    FString& OutError,
    FString& OutErrorCode,
    const TCHAR* PreferredField = TEXT("traceFile"));
bool TryReadHostAndPort(
    const TSharedPtr<FJsonObject>& Payload,
    bool bRequireHost,
    FString& OutHost,
    int32& OutPort,
    FString& OutError,
    FString& OutErrorCode);

bool HandleStartSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleStopSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandlePauseSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleResumeSession(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleGetTraceStatus(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleWriteSnapshot(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleSendSnapshot(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
bool HandleAnalyzeTrace(
    UEngineWireSubsystem* Bridge,
    const FString& RequestId,
    const TSharedPtr<FJsonObject>& Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket);
}
