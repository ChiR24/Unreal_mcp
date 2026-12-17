import { afterEach, describe, expect, it, vi } from 'vitest';

import { createToolCaller, followTask } from '../test-runner.mjs';

const stillRunning = (state: string) => ({
  structuredContent: { success: true, receipt: { task: { taskId: 'T1', state } } },
});
const taskRead = (body: Record<string, unknown>) => ({ structuredContent: { success: true, taskId: 'T1', ...body } });

describe('following a call answered with its task', () => {
  afterEach(() => {
    vi.useRealTimers();
  });

  it('returns a reply that is not a running task as it is', async () => {
    const readTask = vi.fn();
    const reply = { structuredContent: { success: true } };
    await expect(followTask(readTask, reply, Date.now() + 1000, 1)).resolves.toBe(reply);
    expect(reply).not.toHaveProperty('answeredAsTask');
    expect(readTask).not.toHaveBeenCalled();
  });

  it('follows a queued task through running to the reply the call gives', async () => {
    const readTask = vi.fn()
      .mockResolvedValueOnce(taskRead({ state: 'queued' }))
      .mockResolvedValueOnce(taskRead({ state: 'running' }))
      .mockResolvedValueOnce(taskRead({ state: 'done', outcome: { success: true, message: 'Built', data: { n: 1 } } }));
    const judged = await followTask(readTask, stillRunning('queued'), Date.now() + 5000, 1);
    expect(readTask).toHaveBeenCalledTimes(3);
    expect(readTask).toHaveBeenCalledWith('T1');
    expect(judged.isError).toBe(false);
    expect(judged.structuredContent).toEqual({ success: true, message: 'Built', data: { n: 1 }, operation: 'execute' });
    expect(judged.answeredAsTask).toEqual({ taskId: 'T1', state: 'queued' });
  });

  it('judges a failed outcome as a failure', async () => {
    const readTask = vi.fn().mockResolvedValue(taskRead({ state: 'done', outcome: { success: false, errorCode: 'NO_RENDERER' } }));
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1);
    expect(judged.isError).toBe(true);
    expect(judged.structuredContent.errorCode).toBe('NO_RENDERER');
  });

  it('reports a task that ended without a result as a failure, never the running answer', async () => {
    const readTask = vi.fn().mockResolvedValue(taskRead({ state: 'lost', message: 'The editor closed while this task was still running.' }));
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1);
    expect(judged.isError).toBe(true);
    expect(judged.structuredContent).toMatchObject({ success: false, state: 'lost' });
  });

  it('keeps reading through a read that fails or finds the editor blocked', async () => {
    const readTask = vi.fn()
      .mockRejectedValueOnce(new Error('socket hang up'))
      .mockResolvedValueOnce({ structuredContent: { success: false, errorCode: 'EDITOR_BLOCKED' } })
      .mockResolvedValueOnce(taskRead({ state: 'done', outcome: { success: true } }));
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1);
    expect(readTask).toHaveBeenCalledTimes(3);
    expect(judged.isError).toBe(false);
  });

  it('fails as still running once the deadline passes, without reading past it', async () => {
    const readTask = vi.fn().mockResolvedValue(taskRead({ state: 'running' }));
    const deadline = Date.now() + 30;
    const judged = await followTask(readTask, stillRunning('running'), deadline, 5);
    expect(Date.now()).toBeGreaterThanOrEqual(deadline);
    expect(judged.isError).toBe(true);
    expect(judged.structuredContent).toMatchObject({ success: false, errorCode: 'TASK_STILL_RUNNING' });
  });

  it('cancels a running task once it reaches the progress asked, then waits for the stopped work\'s own reply', async () => {
    const readTask = vi.fn()
      .mockResolvedValueOnce(taskRead({ state: 'running', progress: 0.01 }))
      .mockResolvedValueOnce(taskRead({ state: 'running', progress: 0.05 }))
      .mockResolvedValueOnce(taskRead({ state: 'cancelled' }))
      .mockResolvedValueOnce(taskRead({ state: 'cancelled', outcome: { success: false, errorCode: 'CANCELLED', message: 'Cancelled: no texture was written.' } }));
    const send = vi.fn().mockResolvedValue({ structuredContent: { success: true, state: 'cancelled' } });
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1, { atProgress: 0.05, send });
    expect(send).toHaveBeenCalledTimes(1);
    expect(send).toHaveBeenCalledWith('T1');
    expect(readTask).toHaveBeenCalledTimes(4);
    expect(judged.isError).toBe(true);
    expect(judged.structuredContent).toMatchObject({ errorCode: 'CANCELLED', message: 'Cancelled: no texture was written.' });
    expect(judged.answeredAsTask).toMatchObject({ taskId: 'T1', cancelledAtProgress: 0.05 });
    expect(judged.answeredAsTask.stoppedWithinMs).toBeGreaterThanOrEqual(0);
  });

  it('reports no stop time when the cancel came too late and the task ran to its end', async () => {
    const readTask = vi.fn()
      .mockResolvedValueOnce(taskRead({ state: 'running', progress: 0.95 }))
      .mockResolvedValueOnce(taskRead({ state: 'done', outcome: { success: true, message: 'Baked.' } }));
    const send = vi.fn().mockResolvedValue({ structuredContent: { success: false, errorCode: 'NOT_CANCELLABLE' } });
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1, { atProgress: 0.9, send });
    expect(send).toHaveBeenCalledTimes(1);
    expect(judged.isError).toBe(false);
    expect(judged.answeredAsTask).toMatchObject({ taskId: 'T1', cancelledAtProgress: 0.95 });
    expect(judged.answeredAsTask).not.toHaveProperty('stoppedWithinMs');
  });

  it('does not cancel a task that ends before it reaches the progress asked', async () => {
    const readTask = vi.fn()
      .mockResolvedValueOnce(taskRead({ state: 'running', progress: 0.01 }))
      .mockResolvedValueOnce(taskRead({ state: 'done', outcome: { success: true } }));
    const send = vi.fn();
    const judged = await followTask(readTask, stillRunning('running'), Date.now() + 5000, 1, { atProgress: 0.5, send });
    expect(send).not.toHaveBeenCalled();
    expect(judged.isError).toBe(false);
    expect(judged.answeredAsTask).not.toHaveProperty('stoppedWithinMs');
  });

  it('is followed once, by the tool caller, up to the case timeout measured from the call', async () => {
    vi.useFakeTimers();
    const callTool = vi.fn(async (call: { arguments: { tool?: string } }) =>
      call.arguments.tool === 'manage_tools' ? taskRead({ state: 'running' }) : stillRunning('running'));
    const callToolOnce = createToolCaller({ callTool });
    const pending = callToolOnce({ name: 'build_environment', arguments: { action: 'build_lighting' } }, 10_000);
    await vi.advanceTimersByTimeAsync(10_000);
    const judged = await pending;
    expect(judged.structuredContent.errorCode).toBe('TASK_STILL_RUNNING');
    // At 3, 6 and 9 s, and a last read at the 10 s the case allows; no second follow after it.
    expect(callTool.mock.calls.filter(([call]) => call.arguments.tool === 'manage_tools')).toHaveLength(4);
  });
});
