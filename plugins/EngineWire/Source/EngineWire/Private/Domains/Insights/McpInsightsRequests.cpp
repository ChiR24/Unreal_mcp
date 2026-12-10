#include "Domains/Insights/McpInsightsRequests.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpCommandValidate.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Trace/Trace.h"

namespace McpInsights
{
namespace
{
bool IsSafeToken(const FString& Token)
{
    if (Token.IsEmpty() || Token.Len() > 64)
    {
        return false;
    }
    for (int32 Index = 0; Index < Token.Len(); ++Index)
    {
        const TCHAR Ch = Token[Index];
        if (!FChar::IsAlnum(Ch) && Ch != TEXT('_') && Ch != TEXT('-') &&
            Ch != TEXT('.'))
        {
            return false;
        }
    }
    return true;
}

bool ValidateChannels(const FString& RawChannels, FString& OutError)
{
    if (RawChannels.IsEmpty())
    {
        return true;
    }
    if (McpContainsUnsafeCommandSeparator(RawChannels))
    {
        OutError = TEXT("Trace channels contain unsafe separators.");
        return false;
    }
    TArray<FString> Tokens;
    RawChannels.ParseIntoArray(Tokens, TEXT(","), true);
    if (Tokens.IsEmpty())
    {
        OutError = TEXT("Trace channels are empty.");
        return false;
    }
    for (FString& Token : Tokens)
    {
        Token.TrimStartAndEndInline();
        if (!IsSafeToken(Token))
        {
            OutError = TEXT("Trace channels contain unsupported characters.");
            return false;
        }
    }
    return true;
}
}

bool TryReadChannels(
    const TSharedPtr<FJsonObject>& Payload,
    FString& OutChannels,
    FString& OutError)
{
    // channels is declared a string: names between commas.
    if (!Payload->TryGetStringField(TEXT("channels"), OutChannels))
    {
        OutChannels.Empty();
        return true;
    }
    OutChannels.TrimStartAndEndInline();
    return ValidateChannels(OutChannels, OutError);
}

FString NormalizeSubAction(const TSharedPtr<FJsonObject>& Payload)
{
    const FString SubAction =
        McpGetFirstStringField(Payload, {TEXT("subAction"), TEXT("action")}).TrimStartAndEnd().ToLower();
    return SubAction == TEXT("capture_insights_trace") || SubAction == TEXT("start_unreal_insights")
        ? FString(TEXT("start_session"))
        : SubAction;
}

bool WaitForTraceClose(double TimeoutSeconds)
{
#if MCP_HAS_TRACE_CONNECTION_QUERY
    // FTraceAuxiliary::Stop only asks TraceLog to close: its writer closes the file or socket a couple of updates later
    // (it keeps some inertia to capture the events around the stop). Until then IsConnected stays true, and
    // FTraceAuxiliary::Start answers "Already tracing!" without starting anything. Where TraceLog has no worker thread
    // its updates come from the end of each frame, which this wait would block, so it drives them itself
    // (UE::Trace::Update does nothing while the worker thread runs).
    const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
    while (FTraceAuxiliary::IsConnected())
    {
        if (FPlatformTime::Seconds() >= Deadline)
        {
            return false;
        }
        UE::Trace::Update();
        FPlatformProcess::Sleep(0.002f);
    }
#endif
    return true;
}

bool RequestTraceStop(double TimeoutSeconds)
{
    bool bRequested = FTraceAuxiliary::Stop();
#if MCP_HAS_TRACE_CONNECTION_QUERY
    // A trace started a moment ago is still connecting: TraceLog takes its new file or socket on its next update and
    // refuses a stop until then (Writer_Stop answers false while a handle is pending), which left a capture stopped
    // straight after its start running. Ask again once it has connected, driving the updates as WaitForTraceClose does.
    const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
    while (!bRequested && FTraceAuxiliary::IsConnected() && FPlatformTime::Seconds() < Deadline)
    {
        UE::Trace::Update();
        FPlatformProcess::Sleep(0.002f);
        bRequested = FTraceAuxiliary::Stop();
    }
#endif
    return bRequested;
}

bool HasActiveTrace()
{
#if MCP_HAS_TRACE_CONNECTION_QUERY
    if (!FTraceAuxiliary::IsConnected())
    {
        return false;
    }
    // Stop clears the connection type at once while the writer is still closing, so a connected trace with no
    // connection type is usually one being stopped: judged by IsConnected alone it read as running (start_session
    // answered already_started with nothing behind it, and a capture right after a stop was refused). Wait for that
    // close; a trace that stays connected was started outside FTraceAuxiliary (Insights' remote control) and is real.
    if (FTraceAuxiliary::GetConnectionType() == FTraceAuxiliary::EConnectionType::None)
    {
        return !WaitForTraceClose(0.25);
    }
    return true;
#else
    return false;
#endif
}

FString RunningTraceDestination()
{
#if MCP_HAS_TRACE_DESTINATION_STRING
    FString Running = FPaths::ConvertRelativePathToFull(FTraceAuxiliary::GetTraceDestinationString());
    FPaths::NormalizeFilename(Running);
    return Running;
#else
    return FString();
#endif
}

FString ConnectionTypeToString(FTraceAuxiliary::EConnectionType Type)
{
    switch (Type)
    {
    case FTraceAuxiliary::EConnectionType::Network:
        return TEXT("network");
    case FTraceAuxiliary::EConnectionType::File:
        return TEXT("file");
    case FTraceAuxiliary::EConnectionType::None:
        return TEXT("none");
#if MCP_HAS_TRACE_CUSTOM_RELAY
    case FTraceAuxiliary::EConnectionType::Relay:
        return TEXT("relay");
#endif
#if MCP_HAS_TRACE_SECURE_NETWORK
    case FTraceAuxiliary::EConnectionType::SecureNetwork:
        return TEXT("secure_network");
#endif
    default:
        return TEXT("unknown");
    }
}

void AddTraceStatus(TSharedPtr<FJsonObject>& Result)
{
#if MCP_HAS_TRACE_CONNECTION_QUERY
    FGuid SessionGuid;
    FGuid TraceGuid;
    const bool bConnected = FTraceAuxiliary::IsConnected(SessionGuid, TraceGuid);
    Result->SetBoolField(TEXT("connected"), bConnected);
    Result->SetStringField(TEXT("destination"),
        FTraceAuxiliary::GetTraceDestinationString());
    if (bConnected)
    {
        Result->SetStringField(TEXT("sessionGuid"), SessionGuid.ToString());
        Result->SetStringField(TEXT("traceGuid"), TraceGuid.ToString());
    }
    TStringBuilder<512> Channels;
    FTraceAuxiliary::GetActiveChannelsString(Channels);
    Result->SetStringField(TEXT("activeChannels"), Channels.ToString());
    Result->SetStringField(TEXT("connectionType"),
        ConnectionTypeToString(FTraceAuxiliary::GetConnectionType()));
    Result->SetBoolField(TEXT("statusQuerySupported"), true);
#else
    Result->SetBoolField(TEXT("connectedKnown"), false);
    Result->SetBoolField(TEXT("statusQuerySupported"), false);
#endif
#if MCP_HAS_TRACE_SYSTEM_STATUS
    switch (FTraceAuxiliary::GetTraceSystemStatus())
    {
    case FTraceAuxiliary::ETraceSystemStatus::NotAvailable:
        Result->SetStringField(TEXT("traceSystemStatus"), TEXT("not_available"));
        break;
    case FTraceAuxiliary::ETraceSystemStatus::Available:
        Result->SetStringField(TEXT("traceSystemStatus"), TEXT("available"));
        break;
    case FTraceAuxiliary::ETraceSystemStatus::TracingToServer:
        Result->SetStringField(TEXT("traceSystemStatus"), TEXT("tracing_to_server"));
        break;
    case FTraceAuxiliary::ETraceSystemStatus::TracingToFile:
        Result->SetStringField(TEXT("traceSystemStatus"), TEXT("tracing_to_file"));
        break;
#if MCP_HAS_TRACE_CUSTOM_RELAY
    case FTraceAuxiliary::ETraceSystemStatus::TracingToCustomRelay:
        Result->SetStringField(TEXT("traceSystemStatus"),
            TEXT("tracing_to_custom_relay"));
        break;
#endif
#if MCP_HAS_TRACE_SECURE_NETWORK
    case FTraceAuxiliary::ETraceSystemStatus::TracingToSecureNetwork:
        Result->SetStringField(TEXT("traceSystemStatus"),
            TEXT("tracing_to_secure_network"));
        break;
#endif
    default:
        Result->SetStringField(TEXT("traceSystemStatus"), TEXT("unknown"));
        break;
    }
    Result->SetBoolField(TEXT("paused"), FTraceAuxiliary::IsPaused());
#else
    Result->SetStringField(TEXT("traceSystemStatus"), TEXT("unknown"));
#endif
}

FString StartModeToString(ETraceStartMode Mode)
{
    if (Mode == ETraceStartMode::Network)
    {
        return TEXT("network");
    }
    return TEXT("file");
}
}
