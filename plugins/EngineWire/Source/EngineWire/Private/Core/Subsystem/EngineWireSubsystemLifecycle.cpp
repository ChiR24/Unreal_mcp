#include "EngineWireSubsystem.h"

#include "Core/Module/McpOwnPlugin.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "Transport/McpListenPort.h"
#include "EngineWireSettings.h"
#include "Transport/WebSocket/McpBridgeWebSocket.h"
#include "McpConnectionManager.h"
#include "Core/Subsystem/McpRequestErrorDevice.h"
#include "Core/Subsystem/McpEndpointFile.h"
#include "Core/Subsystem/McpNativePort.h"
#include "Core/Requests/McpInflightLedger.h"
#include "Core/Journal/McpChangeJournal.h"
#include "Foundation/Diagnostics/McpDiagnosticsSnapshot.h"
#include "Domains/AudioAuthoring/MetaSound/McpMetaSoundRegister.h"
#include "Domains/Play/McpPlaySession.h"
#include "Domains/Play/Trail/McpPlayTrail.h"
#include "Foundation/Diagnostics/McpWorldTickTimer.h"
#include "Domains/ControlEditor/Checkpoint/McpEditorCheckpoint.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Domains/Log/McpLogHistory.h"
#include "Domains/Log/McpScriptErrors.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/McpLiveStateRevisionTracker.h"
#include "Foundation/McpReadinessState.h"
#include "Foundation/Reflect/McpEngineRoles.h"
#include "Safety/Undo/McpUndoneBlueprints.h"
#include "Framework/Application/SlateApplication.h"

void UEngineWireSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);

    if (IsRunningCommandlet())
    {
        UE_LOG(
            LogEngineWireSubsystem,
            Log,
            TEXT("EngineWireSubsystem skipping initialization - running "
                 "as commandlet (cook/package mode)."));
        return;
    }

    // Cache the diagnostics root on the game thread (socket-thread
    // hooks never resolve project paths), then perform crash-tolerant startup
    // rotation before request acceptance - a non-empty current is promoted to
    // previous so a hard crash in a prior run leaves readable evidence.
    FMcpDiagnosticsSnapshot::Get().InitializeFromGameThread();
    FMcpDiagnosticsSnapshot::Get().RotateOnStartup();
    FMcpLogHistory::Get().Register();
    FMcpScriptErrors::Get().Watch(true);
    McpPlaySession::WatchSessions(); // when each Play session began: what logged assertions read in the game
    McpPlayTrail::Watch(true);
    McpChangeJournal::Start();
    McpSystemControlHandlers::McpWatchMaterialUsage(true);
    McpAudioAuthoring::WatchMetaSoundUndo(true);

    UE_LOG(
        LogEngineWireSubsystem,
        Log,
        TEXT("EngineWireSubsystem initializing."));

    // Explicit although accepting is the default: Deinitialize always calls Stop.
    StartAcceptingAutomationRequests();
    McpStartLiveStateTracking();
    ConnectionManager = MakeShared<FMcpConnectionManager>();
    ConnectionManager->Initialize(GetDefault<UEngineWireSettings>());
    ConnectionManager->SetOnMessageReceived(
        FMcpMessageReceivedCallback::CreateWeakLambda(
            this,
            [this](
                const FString& RequestId,
                const FString& Action,
                const TSharedPtr<FJsonObject>& Payload,
                TSharedPtr<FMcpBridgeWebSocket> Socket,
                const FMcpExpectedRevisions& ExpectedRevisions)
            {
                const EAutomationQueueRejection Reason =
                    QueueAutomationRequest(
                        RequestId, Action, Payload, Socket,
                        ERequestOrigin::WebSocket, ExpectedRevisions);
                if (Reason != EAutomationQueueRejection::None)
                {
                    SendAutomationRejection(Socket, RequestId, Reason);
                }
            }));
    ConnectionManager->SetOnAutomationRequestCancelled(
        FMcpRequestCancelledCallback::CreateWeakLambda(
            this,
            [this](const FString& RequestId)
            {
                CancelAutomationRequest(RequestId);
            }));

    InitializeHandlers();
    ConnectionManager->Start();
    StartNativeTransport();
    // What plays each engine role here, resolved on the first tick (the editor has started by then) for search and
    // describe, which read availability off the game thread.
    McpEngineRoles::ScheduleRefresh();

    TickHandle = FTSTicker::GetCoreTicker().AddTicker(
        FTickerDelegate::CreateUObject(this, &UEngineWireSubsystem::Tick),
        0.0f);
    // The ticker above stops while a modal dialog runs its own loop; this answers what queues meanwhile.
    if (FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().GetOnModalLoopTickEvent().AddUObject(this, &UEngineWireSubsystem::OnModalLoopTick);
    }

    HoldEditorMinimizedAtStartupForMcp();

    // Published only here, at the END of a non-commandlet initialization that
    // registered handlers and installed the ticker. Readiness is a POSITIVE
    // observation: the early commandlet return above leaves it false.
    McpWorldTickTimer::Start();
    McpUndoneBlueprints::Watch();
    FMcpReadinessState::Get().SetEditorReady(true);

    UE_LOG(
        LogEngineWireSubsystem,
        Log,
        TEXT("EngineWireSubsystem Initialized."));
}

void UEngineWireSubsystem::Deinitialize()
{
    // First: Live Coding unloads this module routinely, and a binding left behind would call into unmapped code.
    if (FSlateApplication::IsInitialized())
    {
        FSlateApplication::Get().GetOnModalLoopTickEvent().RemoveAll(this);
    }
    FMcpReadinessState::Get().Reset();
    McpWorldTickTimer::Stop();
    McpUndoneBlueprints::Unwatch();
    StopAcceptingAutomationRequests();
    McpStopLiveStateTracking();
    // An open restore point holds lambdas on engine delegates that outlive this module.
    McpEditorCheckpoint::Shutdown();
    // Enhanced Input holds live on the core ticker, which outlives this module.
    // Live Coding unloads the module routinely, so a hold left registered would
    // tick into code that is no longer mapped.
    StopAllEnhancedInputHoldsForMcp();

    if (TickHandle.IsValid())
    {
        FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
        TickHandle.Reset();
    }

    if (!IsRunningCommandlet())
    {
        UE_LOG(
            LogEngineWireSubsystem,
            Log,
            TEXT("EngineWireSubsystem deinitializing."));
    }

    if (ConnectionManager.IsValid())
    {
        ConnectionManager->Stop();
        ConnectionManager.Reset();
    }

    if (NativeTransport)
    {
        NativeTransport->Shutdown();
        NativeTransport.Reset();
        McpNativePort::SetListening(0);
        McpEndpointFile::WriteClosed();
    }

    CancelAllAutomationRequests();
    FMcpInflightLedger::Get().Stop();

    if (LogCaptureDevice.IsValid())
    {
        if (GLog)
        {
            GLog->RemoveOutputDevice(LogCaptureDevice.Get());
        }
        LogCaptureDevice.Reset();
    }

    if (RequestErrorDevice.IsValid())
    {
        FScopeLock Lock(&ErrorCaptureMutex);
        if (GLog)
        {
            GLog->RemoveOutputDevice(RequestErrorDevice.Get());
        }
        RequestErrorDevice.Reset();
    }

    FMcpDiagnosticsSnapshot::Get().PersistCurrent();
    McpPlaySession::UnwatchSessions();
    McpPlayTrail::Watch(false);
    FMcpLogHistory::Get().Unregister();
    FMcpScriptErrors::Get().Watch(false);
    McpChangeJournal::Stop();
    McpSystemControlHandlers::McpWatchMaterialUsage(false);
    McpAudioAuthoring::WatchMetaSoundUndo(false);

    Super::Deinitialize();
}
bool UEngineWireSubsystem::Tick(float DeltaTime)
{
    if (!UE::IsSavingPackage() && !IsGarbageCollecting() && !IsAsyncLoading() && !WaitForLookFrame())
    {
        ProcessPendingAutomationRequests();
        if (!bProcessingAutomationRequest) // a handler that waits for the engine ticks this too, its pointers in use
        {
            McpHandlerUtils::TrimMeshSources();
        }
    }
    if (NativeTransport)
    {
        NativeTransport->CleanupStaleRequests();
    }
    ReconcileLogCaptureDevice();
    return true;
}

void UEngineWireSubsystem::StartNativeTransport()
{
    // Before any call: calls an earlier editor of this project left running (it ended in them) go to last-crash.json.
    if (const int32 Left = FMcpInflightLedger::Get().Start())
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("The last editor of this project ended while running %d call(s): Saved/MCP/last-crash.json names them."), Left);
    }
    const auto* Settings = GetDefault<UEngineWireSettings>();
    if (!Settings->bEnableNativeMCP)
    {
        return;
    }

    // MCP_NATIVE_PORT picks a per-instance port (several editors at once on distinct ports) without editing committed
    // ini; McpNativePort::Requested is the one rule, shared with the remote door's check of its own port.
    int32 NativePort = McpNativePort::Requested(*Settings);
    const FString EnvNativePort = FPlatformMisc::GetEnvironmentVariable(TEXT("MCP_NATIVE_PORT"));
    int32 EnvPort = 0;
    if (McpNativePort::ParseOverride(EnvNativePort, EnvPort))
    {
        UE_LOG(LogEngineWireSubsystem, Log, TEXT("Native MCP port overridden by env MCP_NATIVE_PORT=%d (project setting NativeMCPPort=%d)"),
            NativePort, Settings->NativeMCPPort);
    }
    else if (!EnvNativePort.IsEmpty())
    {
        UE_LOG(LogEngineWireSubsystem, Warning, TEXT("Ignoring invalid MCP_NATIVE_PORT='%s' (expected an integer 1-65535); using NativeMCPPort=%d"),
            *EnvNativePort, Settings->NativeMCPPort);
    }

    if (ListenNative(NativePort))
    {
        return;
    }
    const bool bTaken = NativePort > 0 && McpPortTaken(TEXT("127.0.0.1"), NativePort);
    UE_LOG(LogEngineWireSubsystem, Error, TEXT("Failed to start Native MCP server on port %d%s"), NativePort,
        bTaken ? TEXT(": another program listens there, most likely another editor. Give this project a port of its own (Project Settings > "
                      "Plugins > EngineWire > Native MCP Port; 0 picks one), or start it with MCP_NATIVE_PORT set. It is tried again for half a minute.")
               : TEXT(""));
    if (bTaken)
    {
        RetryNative(NativePort, 6);
    }
}

// Listens on Port, or for 0 on this project's own port, so editors of several projects never meet on one; a taken one moves
// up. Port is left at the last one tried.
bool UEngineWireSubsystem::ListenNative(int32& Port)
{
    const auto* Settings = GetDefault<UEngineWireSettings>();
    const TSharedPtr<IPlugin> Plugin = McpOwnPlugin();
    const FString PluginDir = Plugin.IsValid() ? Plugin->GetBaseDir() : FString();
    const bool bProjectPort = Port == 0;
    const int32 FirstPort = bProjectPort ? McpEndpointFile::ProjectPort() : Port;
    for (int32 Try = 0; Try < (bProjectPort ? 16 : 1); ++Try)
    {
        Port = bProjectPort ? 49152 + (FirstPort - 49152 + Try) % 16384 : FirstPort;
        NativeTransport = MakeShared<FMcpNativeTransport>(this);
        if (NativeTransport->Start(Port, PluginDir, Settings->bLoadAllToolsOnStart, Settings->NativeMCPInstructions,
                Settings->ListenHost, Settings->bAllowNonLoopback))
        {
            FMcpReadinessState::Get().SetTransportReady(true);
            // Where the stdio proxy finds this server (Saved/MCP/endpoint.json).
            McpEndpointFile::WriteListening(Port);
            McpNativePort::SetListening(Port);
            return true;
        }
    }
    NativeTransport.Reset();
    return false;
}

// An editor that is closing may hold the port a moment longer (restart_editor starts the next one first), so a taken port is
// tried for half a minute. Not longer: taken over once the other editor closes, it would bring that project's clients here.
void UEngineWireSubsystem::RetryNative(const int32 Port, const int32 Left)
{
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Port, Left](float)
    {
        int32 Tried = Port;
        if (!TickHandle.IsValid()) // shut down meanwhile
        {
            return false;
        }
        if (ListenNative(Tried))
        {
            UE_LOG(LogEngineWireSubsystem, Log, TEXT("Port %d is free now: the Native MCP server listens there."), Port);
        }
        else if (Left > 1)
        {
            RetryNative(Port, Left - 1);
        }
        else
        {
            UE_LOG(LogEngineWireSubsystem, Display, TEXT("Port %d is still taken: this editor serves no MCP client until it is started again."), Port);
        }
        return false;
    }), 5.0f);
}
