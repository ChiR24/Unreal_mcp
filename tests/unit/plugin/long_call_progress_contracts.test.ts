/**
 * Source contracts for long calls on the native /mcp surface. A folder delete held the game thread for a quarter
 * of an hour: its own call was cut off by the client at 30 s with nothing said, and every other call answered a
 * bare EDITOR_BLOCKED. Now the editor says what it is working on and how far it has got: the open call hears so
 * from a thread the game thread cannot block, answers with it before the client's limit, a call refused meanwhile
 * says it too, and the delete reports as it goes. The C++ cannot run here, so these pin those rules.
 */

import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

const bridge = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire');
/** Comment bodies explain the rules, so rule checks ignore them. */
const code = (file: string): string =>
  readFileSync(resolve(bridge, file), 'utf8').replace(/\/\*[\s\S]*?\*\//gu, '').replace(/^[ \t]*\/\/.*$/gmu, '');
const body = (source: string, signature: string): string => {
  const start = source.indexOf(signature);
  expect(start, signature).toBeGreaterThan(-1);
  const next = source.indexOf('\nvoid FMcpNativeTransport::', start + signature.length);
  return source.slice(start, next < 0 ? undefined : next);
};

describe('an open call hears from the editor even while the game thread is held', () => {
  const keepalive = code('Private/MCP/Transport/McpNativeTransportKeepalive.cpp');
  const cleanup = code('Private/MCP/Transport/McpNativeTransportCleanup.cpp');

  it('sweeps requests from the keepalive thread, not the game-thread cleanup pass', () => {
    expect(body(keepalive, 'void FMcpNativeTransport::RunKeepaliveLoop()')).toContain('SweepRequestProgress();');
    expect(cleanup).not.toContain('SendSSEProgressUpdate(');
    expect(cleanup).not.toContain('SweepRequestProgress');
  });

  it('answers before a 30 s client limit, after a shader-waiting capture has answered itself', () => {
    expect(keepalive).toContain('constexpr double AnswerRunningAfterSeconds = 27.0;');
    expect(keepalive).toContain('static_assert(AnswerRunningAfterSeconds >= McpShaderWaitMaxSeconds + 2.0');
    expect(body(keepalive, 'void FMcpNativeTransport::RunKeepaliveLoop()')).toContain('TickMs = 1000;');
  });

  it('pings with what the editor is doing, and answers with it as a running or queued task', () => {
    const sweep = body(keepalive, 'void FMcpNativeTransport::SweepRequestProgress()');
    expect(sweep).toContain('WorkOf(RequestId)');
    // Work that goes on after its handler returned (a cook, a lighting build) is described by what it last reported.
    const tasks = code('Private/MCP/Transport/Methods/McpNativeTransportTasks.cpp');
    expect(tasks).toContain('EngineWire::DescribeEditorWork(RequestId)');
    expect(tasks).toContain('(*Found)->LastProgressMessage');
    const answer = body(keepalive, 'void FMcpNativeTransport::AnswerStillRunning(');
    expect(answer).toContain('bAnsweredRunning.exchange(true)');
    expect(answer).toContain('Subsystem->IsAutomationRequestWaiting(RequestId)');
    expect(answer).toContain('bWaiting ? TEXT("queued") : TEXT("running")');
    expect(answer).toContain('McpBuildSuccessReceipt(Conn->CapabilityId, Data, McpReceiptContextOf(*Conn), Raw, Message)');
    // The idempotency slot is settled by the work's own completion, never by the early answer.
    expect(answer).not.toContain('McpSettleIdempotency');
  });

  it('keeps an answered call until its work completes, writing nothing more to it', () => {
    expect(cleanup).toMatch(/Now - Conn->StartTime > Conn->MaxLifetimeSeconds\s*\|\| \(!Conn->bAnsweredRunning\.load\(\)/u);
    const pending = code('Private/MCP/Transport/Methods/McpNativeTransportPendingRequests.cpp');
    expect(pending).toContain('if (!Conn->Socket || Conn->bAnsweredRunning.load())');
    expect(pending).toContain('McpSettleIdempotency(Conn->IdempotencySlot, bReportedSuccess, ReportedResult);');
  });

  // Past the answer the call's own reply went only to the log; a client could not read it.
  it('keeps an answered call and its outcome for manage_tools get_task_result, readable only by its sender', () => {
    const answer = body(keepalive, 'void FMcpNativeTransport::AnswerStillRunning(');
    // The principal is the session's when the call came in (Conn->Principal): an answered call may outlive its session.
    expect(answer).toMatch(/TaskResults\.NoteRunning\(RequestId, Conn->Principal,\s/u);
    expect(code('Private/MCP/Transport/Methods/McpNativeTransportGatewayStream.cpp')).toMatch(/const FMcpCapabilityPrincipal Caller = GetSessionPrincipal\(SessionId\);\s*Conn->Principal = McpNativeCallOwner\(Caller\);/u);
    expect(answer.indexOf('TaskResults.NoteRunning(')).toBeLessThan(answer.indexOf('SendSSEFrame('));
    expect(answer).toContain('manage_tools get_task_result taskId %s');
    const pending = code('Private/MCP/Transport/Methods/McpNativeTransportPendingRequests.cpp');
    expect(pending).toContain('TaskResults.NoteDone(RequestId, Conn->Principal, McpTaskOutcome(bReportedSuccess, ReportedMessage, ReportedErrorCode, ReportedResult), ToolResult);');
    const local = code('Private/MCP/Transport/Methods/McpNativeTransportDynamicTools.cpp');
    expect(local).toContain('if (Action == TEXT("get_task_result") || Action == TEXT("cancel_task"))');
    expect(local).toContain('TaskResults.Find(TaskId, Principal, Task)');
    expect(code('Private/MCP/Tasks/McpTaskStore.cpp')).toContain('!Entry->Principal.Equals(Principal, ESearchCase::CaseSensitive)');
  });

  // A task the editor was running when it closed used to vanish; a cancel used to stop only a call still queued.
  it('keeps tasks on disk, reports one lost to a restart, and cancels only what can stop', () => {
    const store = code('Private/MCP/Tasks/McpTaskStoreDisk.cpp');
    expect(store).toContain('LostMessage()');
    expect(code('Private/MCP/Transport/McpNativeTransportLifecycle.cpp')).toContain('TaskResults.SetDirectory(');
    const tasks = code('Private/MCP/Transport/Methods/McpNativeTransportTasks.cpp');
    // Accepted under the queue lock where a running work commits: a cancel told "stopped" never meets a work that then writes.
    expect(tasks).toContain('Subsystem->ClaimAutomationRequestCancellation(TaskId)');
    const queue = code('Private/Core/Subsystem/EngineWireSubsystemRequestQueueCancellation.cpp');
    const member = (signature: string): string => {
      const start = queue.indexOf(signature);
      expect(start, signature).toBeGreaterThan(-1);
      return queue.slice(start, queue.indexOf('\n}', start));
    };
    const commit = member('bool UEngineWireSubsystem::CommitAutomationRequest(');
    expect(commit).toContain('ClaimedAutomationRequestIds.Contains(RequestId)');
    expect(commit).toContain('AutomationRequestCancellationCallbacks.Remove(RequestId);');
    expect(member('bool UEngineWireSubsystem::ClaimAutomationRequestCancellation(')).toContain('AutomationRequestCancellationCallbacks.Contains(RequestId)');
    expect(tasks).toContain('TaskResults.NoteCancelRequested(TaskId);');
    // The stop runs after the answer is written: CancelAutomationRequest waits on the execution barrier.
    const cancel = tasks.slice(tasks.indexOf('if (Method == TEXT("tasks/cancel"))'));
    expect(cancel.indexOf('Reply(')).toBeLessThan(cancel.indexOf('Subsystem->CancelAutomationRequest(CancelId);'));
    const cleanup = code('Private/MCP/Transport/McpNativeTransportCleanup.cpp');
    expect(cleanup).toContain('HasAutomationRequestCancellation');
  });

  // A task outlives its session (expired or DELETEd), so its end and its handle are read with the call's own principal.
  it('reads a task with the principal kept on the call or waiter, never the session it came in on', () => {
    const waiters = code('Private/MCP/Transport/Methods/McpNativeTransportTaskWaiters.cpp');
    expect(waiters).toContain('TaskResults.Find(TaskId, Waiters[0]->Principal, Task)');
    expect(waiters).not.toContain('GetSessionPrincipal');
    expect(body(keepalive, 'void FMcpNativeTransport::AnswerStillRunning(')).toContain('TaskResults.Find(RequestId, Conn->Principal, Kept);');
    expect(body(keepalive, 'void FMcpNativeTransport::AnswerStillRunning(')).not.toContain('GetSessionPrincipal');
    const tasks = code('Private/MCP/Transport/Methods/McpNativeTransportTasks.cpp');
    expect(tasks.indexOf('Waiter->Principal = Principal;')).toBeLessThan(tasks.indexOf('TaskWaiters.Add(TaskId, Waiter);'));
  });

  // A queued call that started between a separate check and the cancel was reported "cancelled before it started".
  it('checks and drops a queued call under one queue lock when a task is cancelled', () => {
    const tasks = code('Private/MCP/Transport/Methods/McpNativeTransportTasks.cpp');
    const cancel = tasks.slice(tasks.indexOf('EMcpTaskCancel FMcpNativeTransport::CancelTask('), tasks.indexOf('bool FMcpNativeTransport::HandleTaskRequest('));
    expect(cancel).toContain('Subsystem->TryCancelWaitingAutomationRequest(TaskId)');
    expect(cancel).not.toContain('IsAutomationRequestWaiting');
    const queue = code('Private/Core/Subsystem/EngineWireSubsystemRequestQueueCancellation.cpp');
    const tryCancel = queue.slice(queue.indexOf('bool UEngineWireSubsystem::TryCancelWaitingAutomationRequest('), queue.indexOf('bool UEngineWireSubsystem::CancelAllAutomationRequests()'));
    expect(tryCancel.match(/FScopeLock/gu)).toHaveLength(1);
    expect(tryCancel).toContain('CanceledAutomationRequestIds.Add(RequestId);');
  });

  it('never takes the execution lock a running handler holds', () => {
    const header = code('Public/EngineWireSubsystem.h');
    const waiting = header.slice(header.indexOf('bool IsAutomationRequestWaiting('));
    expect(waiting.slice(0, waiting.indexOf('}'))).not.toContain('AutomationRequestExecutionMutex');
    expect(keepalive).not.toContain('CancelAutomationRequest');
  });
});

describe('every call says what the editor is busy with', () => {
  const responses = code('Private/Core/Subsystem/EngineWireSubsystemResponses.cpp');

  it('names the work and its progress when a call is refused for a held game thread', () => {
    const rejection = code('Private/Core/Subsystem/EngineWireSubsystemRequestQueueCancellation.cpp');
    const stalled = rejection.slice(rejection.indexOf('case EAutomationQueueRejection::GameThreadStalled:'));
    expect(stalled.slice(0, stalled.indexOf('break;'))).toContain('EngineWire::DescribeEditorWork()');
  });

  // A test run answers later and then holds the editor for minutes outside any handler: a call refused meanwhile was
  // told of "a modal dialog or a blocking operation". It is told which call is still running.
  it('names a call that answers later when no handler is running', () => {
    const rejection = code('Private/Core/Subsystem/EngineWireSubsystemRequestQueueCancellation.cpp');
    const stalled = rejection.slice(rejection.indexOf('case EAutomationQueueRejection::GameThreadStalled:'));
    expect(stalled).toContain('if (Work.IsEmpty() && FMcpInflightLedger::Get().NewestWaiting(Waiting, WaitingSeconds))');
    expect(stalled).toContain('a call that answers later, is still running (sent %.0f s ago)');
    const ledger = code('Private/Core/Requests/McpInflightLedger.cpp');
    const newest = ledger.slice(ledger.indexOf('bool FMcpInflightLedger::NewestWaiting('));
    const newestBody = newest.slice(0, newest.indexOf('\n}\n'));
    expect(newestBody).toContain('FScopeLock Guard(&Mutex);');
    expect(newestBody).toContain('if (Entries[Index].bLatent)');
  });

  it('records progress for the work in flight and sends it to whichever transport holds the call', () => {
    const send = responses.slice(responses.indexOf('void UEngineWireSubsystem::SendProgressUpdate('));
    expect(send).toContain('EngineWire::ReportInFlightProgress(RequestId, Percent, Message);');
    expect(send).toContain('NativeTransport->SendSSEProgressUpdate(RequestId, Percent, Message);');
    expect(send).not.toContain('Origin == ERequestOrigin::NativeHTTP');
  });

  it('describes the action in flight, how long it has run, its last progress and the shader queue', () => {
    const process = code('Private/Core/Requests/McpProcessRequest.cpp');
    expect(process).toContain('if (GInFlightAction.IsEmpty() || RequestId != GInFlightRequestId) return;');
    expect(process).toContain('const int32 Shaders = McpShaderJobsRemaining();');
    expect(process).toContain('EngineWire::SetInFlightAction(RequestId,');
  });
});

describe('a folder delete reports as it goes', () => {
  const folder = code('Private/Safety/McpSafeOperationsFolderDelete.h');
  const assets = code('Private/Safety/McpSafeOperationsFolderDeleteAssets.h');

  it('removes unloaded files nothing outside the delete references, without loading them', () => {
    expect(folder).toContain('FindObject<UPackage>(nullptr, *PackageName)');
    expect(folder).toContain('return !Deleted(Ref.PackageName.ToString());');
    expect(folder).toContain('Registry.ScanModifiedAssetFiles(Removed);');
    expect(folder).toContain('FolderDeleteInternal::DeleteUnloadedAssetFiles(FolderPath, AlsoDeleted, OtherAssets, Progress);');
  });

  it('runs the engine delete in passes, each reporting how far it has got', () => {
    expect(assets).toContain('const int32 PassSize = FMath::Max(100, SafeAssets.Num() / 20 + 1);');
    expect(assets).toMatch(/for \(int32 First = 0; First < SafeAssets\.Num\(\); First \+= PassSize\)\s*\{[\s\S]*?Progress\(/u);
  });

  it('passes the progress and the rest of the request from the delete handler', () => {
    const handler = code('Private/Domains/AssetWorkflow/Operations/Delete/McpAssetDelete.cpp');
    expect(handler).toContain('McpSafeOperations::McpSafeDeleteFolder(SafePath, &Remaining, Report, DeleteSet)');
    expect(handler).toMatch(/SendProgressUpdate\(RequestId, \(PathIndex \+ Percent \/ 100\.0f\) \* 100\.0f \/ Total,/u);
  });
});

// A cancel answered "stopped" used to meet a compile already writing its asset, which went on writing.
describe('a Character compile commits before a write a cancel cannot take back', () => {
  const pack = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWireCharacter/Private');
  const read = (file: string): string =>
    readFileSync(resolve(pack, file), 'utf8').replace(/\/\*[\s\S]*?\*\//gu, '').replace(/^[ \t]*\/\/.*$/gmu, '');
  const before = (source: string, first: string, then: string): void => {
    expect(source.indexOf(first), first).toBeGreaterThan(-1);
    expect(source.indexOf(then), then).toBeGreaterThan(source.indexOf(first));
  };

  it('writes nothing once a cancel was accepted, and is refused a cancel once it writes', () => {
    const work = read('McpCharWork.h');
    expect(work).toContain('Self.CommitAutomationRequest(Run.RequestId)');
    expect(work).toContain('Self.IsAutomationRequestCancellationClaimed(Run.RequestId)');
    before(read('Bake/McpBakeAnswer.cpp'), 'McpCharWork::Commit(Self, Run)', 'WriteTextures(');
    before(read('Sculpt/McpSculptActions.cpp'), 'McpCharWork::Commit(Self, Run)', 'McpWriteStaticMesh(');
    const hard = read('HardSurface/McpHardSurfaceHandlers.cpp');
    // The write past the empty-result branch, whose own commit only answers EMPTY_RESULT: the commit that guards the
    // write must be on this path.
    const write = sliceBetween(sliceBetween(hard, 'void HsWrite(', 'bool HandleCompileHardSurface('), 'HsCheckOutput(*C', 'McpCharWork::Then(');
    expect(write, 'HsWrite past its empty result').toContain('McpWriteStaticMesh(');
    before(write, 'McpCharWork::Commit(Self, Run)', 'McpWriteStaticMesh(');
    before(write, 'McpWriteStaticMesh(', 'McpCharWork::Reopen(Self, Run)');
    const answer = hard.slice(hard.indexOf('void HsAnswer('), hard.indexOf('void HsWrite('));
    // The commit that places comes after the asset is read again and found the version proved; an answer without a
    // verdict (deleted, changed, not read again) commits too, so a cancel accepted first is answered CANCELLED.
    const placing = answer.slice(answer.indexOf('McpCharRevision::Same(Now, C->Stored)'));
    before(placing, 'McpCharWork::Commit(Self, Run)', 'PlaceActor(');
    const unproved = answer.slice(answer.indexOf('auto Unproved'), answer.indexOf('McpCharRevision::Same(Now, C->Stored)'));
    before(unproved, 'McpCharWork::Commit(Self, Run)', 'Self.SendAutomationResponse(');
  });

  it('publishes a bake only for the meshes it read', () => {
    const answer = read('Bake/McpBakeAnswer.cpp');
    before(answer, 'InputsAsRead(*W, ChangedPath)', 'WriteTextures(');
    expect(answer).toContain('TEXT("ASSET_CHANGED")');
  });
});

describe('a call sent while the editor starts', () => {
  it('waits in the queue until the first frame instead of being refused as if a dialog held the editor', () => {
    // five of 36 refusals in two days: the server answers up to a minute before the startup level is open
    const sessions = code('Private/MCP/Transport/McpNativeTransportSessions.cpp');
    expect(sessions).toMatch(/if \(GFrameCounter > 0 && Heartbeat > 0\.0 && FPlatformTime::Seconds\(\) - Heartbeat > UEngineWireSubsystem::GameThreadStallSeconds\)/u);
    expect(sessions.indexOf('GFrameCounter > 0')).toBeLessThan(sessions.indexOf('Subsystem->QueueAutomationRequest('));
  });

  it('is told meanwhile that Unreal is still starting', () => {
    const work = sliceBetween(code('Private/Core/Requests/McpProcessRequest.cpp'), 'FString DescribeEditorWork(', 'return Work;');
    expect(work).toMatch(/if \(GFrameCounter == 0\) Work \+= FString::Printf\(TEXT\("%sstill starting \(%\.0f s since its launch\)"\)/u);
  });
});
