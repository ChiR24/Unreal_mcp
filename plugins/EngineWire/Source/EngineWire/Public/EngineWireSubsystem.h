#pragma once

#include <atomic>

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "EditorSubsystem.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"
#include "EngineWireLog.h"
#include "McpQueueFairness.h"
#include "Runtime/Launch/Resources/Version.h"
#include "Templates/SharedPointer.h"

class AActor;
struct FMcpCapabilityPrincipal;
class FMcpBridgeWebSocket;
class FMcpNativeTransport;
class UBlueprint;
class USkeleton;
class UEngineWireSubsystem;
enum class EMcpStateKind : uint8;

namespace EngineWire
{
// Returns the automation action currently executing on the bridge (empty when idle). Thread-safe; readable
// off-thread even while a handler blocks the game thread, so external tooling (e.g. a watchdog) can attribute
// a stall to the tool in flight. Publisher lives in Core/Requests/McpProcessRequest.cpp.
ENGINEWIRE_API FString GetInFlightAction();
// Records the latest progress of RequestId when it is the handler in flight; SendProgressUpdate calls it.
ENGINEWIRE_API void ReportInFlightProgress(const FString& RequestId, float Percent, const FString& Message);
// One line saying what Unreal is doing right now, for a reader off the game thread: the handler in flight, how long
// it has run and its last progress ("working on" when it is ForRequestId's own handler, "busy with" otherwise), plus
// shaders still compiling. Empty when nothing is known to be running.
ENGINEWIRE_API FString DescribeEditorWork(const FString& ForRequestId = FString());
}

#define MCP_DECLARE_ACTION_HANDLER(Name) bool Name(const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
#define MCP_DECLARE_PAYLOAD_HANDLER(Name) bool Name(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> RequestingSocket)
#include "EngineWireSubsystemActionRoutingDeclarations.h"
#include "EngineWireSubsystemActorControlDeclarations.h"
#include "EngineWireSubsystemAssetToolingDeclarations.h"
#include "EngineWireSubsystemAssetWorkflowDeclarations.h"
#include "EngineWireSubsystemAuthoringDeclarations.h"
#include "EngineWireSubsystemDomainRoutingDeclarations.h"
#include "EngineWireSubsystemEditorControlDeclarations.h"
#include "EngineWireSubsystemEnvironmentMediaDeclarations.h"
#include "EngineWireSubsystemGraphSystemDeclarations.h"
#include "EngineWireSubsystemPropertyCollectionDeclarations.h"
#include "EngineWireSubsystemSequenceDeclarations.h"
#include "EngineWireSubsystemSkeletonDeclarations.h"

#include "EngineWireSubsystem.generated.h"

enum class ERequestOrigin : uint8
{
  WebSocket,
  NativeHTTP
};

enum class EAutomationQueueRejection : uint8
{
    None, NotAccepting, AlreadyCanceled, QueueFull, SessionQueueFull, GameThreadStalled
};

UCLASS()
class ENGINEWIRE_API UEngineWireSubsystem : public UEditorSubsystem
{
  GENERATED_BODY()

public:
  virtual void Initialize(FSubsystemCollectionBase& Collection) override;
  virtual void Deinitialize() override;

  /** Fan a log automation_event out to the log subscribers on both transports that may read it: MayRead is asked with
   *  each subscriber's principal (a bridge socket's, a /mcp session's). */
  void BroadcastAutomationEvent(const TSharedPtr<FJsonObject>& Event,
                                TFunctionRef<bool(const FMcpCapabilityPrincipal&)> MayRead);

  void SendAutomationResponse(
      TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
      const FString& RequestId,
      bool bSuccess,
      const FString& Message,
      const TSharedPtr<FJsonObject>& Result = nullptr,
      const FString& ErrorCode = FString(),
      ERequestOrigin Origin = ERequestOrigin::WebSocket);
  void SendAutomationError(
      TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
      const FString& RequestId,
      const FString& Message, const FString& ErrorCode);
  void SendAutomationRejection(
      TSharedPtr<FMcpBridgeWebSocket> TargetSocket,
      const FString& RequestId, EAutomationQueueRejection Reason);
  /** How long the game thread may go without a tick before a new request is refused EDITOR_BLOCKED, in seconds. */
  static constexpr int32 GameThreadStallSeconds = 15;
  /** The same while one of the server's own calls holds it: that ends by itself, so a new request waits its turn. */
  static constexpr int32 OwnCallStallSeconds = 60;
  /** The typed code and message every surface answers a queue rejection with. */
  static void DescribeQueueRejection(EAutomationQueueRejection Reason, FString& OutCode, FString& OutMessage);
  void SendProgressUpdate(
      const FString& RequestId,
      float Percent = -1.0f,
      const FString& Message = TEXT(""),
      bool bStillWorking = true,
      ERequestOrigin Origin = ERequestOrigin::WebSocket);

  using FAutomationHandler = TFunction<bool(
      const FString&,
      const FString&,
      const TSharedPtr<FJsonObject>&,
      TSharedPtr<FMcpBridgeWebSocket>)>;

  bool RegisterHandler(const FString& Action, FAutomationHandler Handler);
  // Runs Action's handler at once inside the request already running (a script's step), with none of the queue's
  // checks: the caller has made them. False when no handler takes it.
  bool RunHandlerInProcess(const FString& RequestId, const FString& Action, const TSharedPtr<FJsonObject>& Payload,
                           TSharedPtr<FMcpBridgeWebSocket> Socket);
  // Work that edits after its handler returned (a ticker) and then answers: run inside this, it gets the brackets a
  // dispatch opens (error capture, change watch, undo ledger, journal), so its reply is enriched as a direct one is.
  // Inside another request's dispatch it runs on the editor's next tick instead, so Work owns what it uses.
  void RunLatentReply(const FString& RequestId, const FString& Action, TFunction<void()> Work);
  // Work that calls an engine wait which ticks the core ticker itself (the material baker waiting on mip streaming):
  // nested inside this subsystem's own ticker callback, that tick asserts. It runs on the editor's next tick instead,
  // outside the core ticker, as the request's latent reply, with no other request dispatched in the middle of it.
  void RunOutsideTicker(const FString& RequestId, const FString& Action, TFunction<void()> Work);
  // Whether a request's dispatch is open on the game thread now (an engine wait inside it may be running the caller):
  // work handed to RunLatentReply then waits for the editor's next tick.
  bool IsProcessingAutomationRequest() const { return bProcessingAutomationRequest; }

  struct FRequestErrorCapture
  {
    TArray<FString> ErrorMessages;
    TArray<FString> WarningMessages;
    int32 ErrorCount = 0;
    int32 WarningCount = 0;
    bool bErrorMessagesTruncated = false;
    bool bWarningMessagesTruncated = false;
    uint32 CapturingThreadId = 0;
    bool bActive = false;
    // A handled ensure's report being read (McpEnsureReport::Classify), and the warning it became.
    uint8 EnsureReportState = 0;
    int32 EnsureWarning = INDEX_NONE;

    void Reset();
  };

  void BeginErrorCapture();
  TArray<FString> EndErrorCapture();
  // A call that has not answered when its dispatch (or a latent step) ends keeps the warnings captured so far, which a
  // fresh capture would drop: HoldCapturedWarnings before the bracket ends, ReturnHeldWarnings after the next begins.
  void HoldCapturedWarnings(const FString& RequestId);
  void ReturnHeldWarnings(const FString& RequestId);
  bool HasCapturedErrors() const;
  int32 GetCapturedErrorCount() const;
  TArray<FString> GetCapturedErrorMessages() const;
  // The warnings captured so far, sanitized as a reply lists them: a step that answers later carries them to its script.
  TArray<FString> GetCapturedWarningMessages() const;
  // What the request running now captured so far: a script that waits on a step keeps what this bracket's reply would
  // have said of it, for the reply a later bracket sends.
  FRequestErrorCapture CopyErrorCapture() const;
  // Drops captured log lines a later step supersedes; that step logs again if it still fails.
  void ForgetCapturedMessages(TFunctionRef<bool(const FString&)> Matches);

  friend class FMcpRequestErrorDevice;

private:
  FRequestErrorCapture CurrentErrorCapture;
  mutable FCriticalSection ErrorCaptureMutex;
  TSharedPtr<class FMcpRequestErrorDevice> RequestErrorDevice;

public:
  bool Tick(float DeltaTime);
  EAutomationQueueRejection QueueAutomationRequest(
      const FString& RequestId,
      const FString& Action,
      const TSharedPtr<FJsonObject>& Payload,
      TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
      ERequestOrigin Origin = ERequestOrigin::WebSocket,
      const TMap<EMcpStateKind, int64>& ExpectedRevisions = TMap<EMcpStateKind, int64>(),
      const FString& SessionKey = FString());
  // Cancel API contract: best-effort, advisory bool return. The function is
  // idempotent and only operates on QUEUED requests — a request that is
  // already executing inside ProcessAutomationRequest cannot be interrupted
  // by this API. The bool is true when the call did any meaningful work
  // (removed a queued request, or invoked a registered cancellation
  // callback). It is false when the request id was already gone. Callers
  // should not branch on the return value to decide whether to retry.
  //
  // For long-running handlers that need cooperative cancellation, the
  // request id can be observed via a registered
  // callback (RegisterAutomationRequestCancellation) that fires AFTER the
  // in-flight work has finished. The callback is for "your slot is now
  // free, please release external resources" — not for "abort the work."
  // Returning a richer enum (Cancelled / WasAlreadyDone / NotFound) was
  // considered but rejected to keep the public API surface minimal — none
  // of the current callers branch on the return value.
  bool CancelAutomationRequest(const FString& RequestId);
  bool CancelAutomationRequests(const TArray<FString>& RequestIds);
  // Drops RequestId if its handler has not started: a queued request leaves the queue, and one already taken into
  // the current batch is marked so the drain skips it. The check and the drop happen under one queue lock, so true
  // means the handler never runs and false means it was not waiting (running, done or unknown).
  bool TryCancelWaitingAutomationRequest(const FString& RequestId);
  bool CancelAllAutomationRequests();
  bool RegisterAutomationRequestCancellation(
      const FString& RequestId,
      TFunction<void()> Callback);
  void ClearAutomationRequestCancellation(const FString& RequestId);
  // True while RequestId's work registered a way to stop it (RegisterAutomationRequestCancellation), i.e. a cancel
  // really stops it: a package's UAT, a lighting build, a shader compile. Takes only the queue lock.
  bool HasAutomationRequestCancellation(const FString& RequestId)
  {
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    return AutomationRequestCancellationCallbacks.Contains(RequestId);
  }
  // A cancel of RequestId's running work, accepted under the queue lock: true while the work can still be stopped (it
  // registered a stop and has not passed its point of no return), and the cancel is then noted for the work to see
  // before its stop has run (IsAutomationRequestCancellationClaimed). A cancel answered "stopped" thus never meets a
  // work that goes on to write.
  bool ClaimAutomationRequestCancellation(const FString& RequestId);
  bool IsAutomationRequestCancellationClaimed(const FString& RequestId);
  // A running work's point of no return, under the same lock: false when a cancel was accepted first (the work writes
  // nothing more); otherwise its stop is dropped, so a cancel from now on is answered as one that cannot stop it.
  bool CommitAutomationRequest(const FString& RequestId);
  // A modal dialog runs its own loop, which never ticks the queue drain: every request still queued is answered
  // EDITOR_MODAL_ACTIVE naming the dialog, without running. Returns how many were answered.
  int32 AnswerQueuedRequestsDuringModal(const FString& DialogTitle);
  // The EDITOR_MODAL_ACTIVE answer itself, for a request that is not run because a dialog is up.
  void SendModalRefusal(TSharedPtr<FMcpBridgeWebSocket> Socket, const FString& RequestId, const FString& DialogTitle, ERequestOrigin Origin);

  TSharedPtr<class FMcpConnectionManager> ConnectionManager;
  TSharedPtr<FMcpNativeTransport> NativeTransport;


  struct FPendingAutomationRequest
  {
    FString RequestId;
    FString Action;
    TSharedPtr<FJsonObject> Payload;
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket;
    ERequestOrigin Origin = ERequestOrigin::WebSocket;
    TMap<EMcpStateKind, int64> ExpectedRevisions;
    FString SessionKey;
  };
  TArray<FPendingAutomationRequest> PendingAutomationRequests;
  TSet<FString> CanceledAutomationRequestIds;
  TSet<FString> InFlightAutomationRequestIds;
  TSet<FString> ActiveAutomationRequestIds;
  TMap<FString, TFunction<void()>> AutomationRequestCancellationCallbacks;
  TSet<FString> ClaimedAutomationRequestIds; // cancels accepted for running work (ClaimAutomationRequestCancellation)
  FCriticalSection PendingAutomationRequestsMutex;
  FCriticalSection AutomationRequestExecutionMutex;
  // True while RequestId is queued and its handler has not started. Takes only the queue lock, never the
  // execution lock a running handler holds, so it answers at once from any thread.
  bool IsAutomationRequestWaiting(const FString& RequestId)
  {
    FScopeLock Lock(&PendingAutomationRequestsMutex);
    return (InFlightAutomationRequestIds.Contains(RequestId) && !ActiveAutomationRequestIds.Contains(RequestId))
        || PendingAutomationRequests.ContainsByPredicate(
               [&RequestId](const FPendingAutomationRequest& Queued) { return Queued.RequestId == RequestId; });
  }
  // Queue-time gate only. StopAcceptingAutomationRequests() prevents new
  // requests from entering the queue but does NOT interrupt requests that are
  // already executing inside ProcessAutomationRequest. To wait for in-flight
  // work to drain, callers should follow stop with CancelAllAutomationRequests()
  // and poll ActiveAutomationRequestIds.IsEmpty() under the request mutex.
  bool bAcceptingAutomationRequests = true;
  static constexpr int32 MaxPendingAutomationRequests = 64;
  static constexpr int32 MaxAutomationRequestsPerTick = 16;
  // Round-robin rotation + single-mutation-lane guard. See McpQueueFairness.h.
  FMcpQueueFairnessState QueueFairness;
  void ProcessPendingAutomationRequests();
  // True while a queued call that draws a look waits for the next engine frame, whose start captures the sky light it is
  // lit by (Domains/Inspect/Look/McpLookFrameSky.cpp).
  bool WaitForLookFrame();

  ERequestOrigin CurrentRequestOrigin = ERequestOrigin::WebSocket;

  TSharedPtr<FOutputDevice> LogCaptureDevice;

private:
  FTSTicker::FDelegateHandle TickHandle;
  TMap<FString, FAutomationHandler> AutomationHandlers;
  void InitializeHandlers();
  void StartAcceptingAutomationRequests();
  void StopAcceptingAutomationRequests();
  void StartNativeTransport();
  bool ListenNative(int32& Port);
  void RetryNative(int32 Port, int32 Left);
  void ReconcileLogCaptureDevice();
  // Bound to FSlateApplication's modal-loop tick, which runs on the game thread while a dialog is up.
  void OnModalLoopTick(float DeltaTime);

  MCP_SUBSYSTEM_PROPERTY_COLLECTION_DECLARATIONS
  MCP_SUBSYSTEM_ACTION_ROUTING_DECLARATIONS
  MCP_SUBSYSTEM_ENVIRONMENT_MEDIA_DECLARATIONS
  MCP_SUBSYSTEM_ASSET_TOOLING_DECLARATIONS
  MCP_SUBSYSTEM_AUTHORING_DECLARATIONS
  MCP_SUBSYSTEM_GRAPH_SYSTEM_DECLARATIONS
  MCP_SUBSYSTEM_SKELETON_DECLARATIONS
  MCP_SUBSYSTEM_DOMAIN_ROUTING_DECLARATIONS
  MCP_SUBSYSTEM_SEQUENCE_DECLARATIONS
  MCP_SUBSYSTEM_ACTOR_CONTROL_DECLARATIONS
  MCP_SUBSYSTEM_EDITOR_CONTROL_DECLARATIONS
  MCP_SUBSYSTEM_ASSET_WORKFLOW_DECLARATIONS

  TMap<FString, FTransform> CachedActorSnapshots;
  bool bProcessingAutomationRequest = false;

  // ExpectedRevisions and SessionKey are carried so the deferral and reentrancy
  // re-queues below can hand them back to QueueAutomationRequest. Without them
  // a re-queued request silently reverted to the parameter defaults: the
  // live-state pins vanished (so the stale-state precondition gate was skipped
  // entirely on the second drain) and the request fell into the anonymous
  // session lane, which is also exempt from the per-session admission cap.
  void ProcessAutomationRequest(
      const FString& RequestId,
      const FString& Action,
      const TSharedPtr<FJsonObject>& Payload,
      TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
      ERequestOrigin Origin = ERequestOrigin::WebSocket,
      const TMap<EMcpStateKind, int64>& ExpectedRevisions = TMap<EMcpStateKind, int64>(),
      const FString& SessionKey = FString());

  friend struct FMcpLevelHandlerAccess;
  friend struct FMcpUiHandlerAccess;
  friend class FMcpNativeTransport;
  friend class FMcpAutomationShutdownCancellationTest;
};

#undef MCP_SUBSYSTEM_ASSET_WORKFLOW_DECLARATIONS
#undef MCP_SUBSYSTEM_EDITOR_CONTROL_DECLARATIONS
#undef MCP_SUBSYSTEM_ACTOR_CONTROL_DECLARATIONS
#undef MCP_SUBSYSTEM_SEQUENCE_DECLARATIONS
#undef MCP_SUBSYSTEM_DOMAIN_ROUTING_DECLARATIONS
#undef MCP_SUBSYSTEM_SKELETON_DECLARATIONS
#undef MCP_SUBSYSTEM_GRAPH_SYSTEM_DECLARATIONS
#undef MCP_SUBSYSTEM_AUTHORING_DECLARATIONS
#undef MCP_SUBSYSTEM_ASSET_TOOLING_DECLARATIONS
#undef MCP_SUBSYSTEM_ENVIRONMENT_MEDIA_DECLARATIONS
#undef MCP_SUBSYSTEM_ACTION_ROUTING_DECLARATIONS
#undef MCP_SUBSYSTEM_PROPERTY_COLLECTION_DECLARATIONS
#undef MCP_DECLARE_PAYLOAD_HANDLER
#undef MCP_DECLARE_ACTION_HANDLER
