import { readdirSync, readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

const socketDir = resolve(
  process.cwd(),
  'plugins/EngineWire/Source/EngineWire/Private/Transport/WebSocket',
);
const read = (name: string): string => readFileSync(join(socketDir, name), 'utf8');

describe('WebSocket connection teardown contract', () => {
  it('takes its weak handle only where an owner holds the connection, never on the worker', () => {
    const sources = readdirSync(socketDir).filter((name) => name.endsWith('.cpp'));
    const asWeakCalls = sources.flatMap((name) =>
      [...read(name).matchAll(/AsWeak\(\)/gu)].map(() => name),
    );
    // Connect and Listen take it, once each, before the worker starts.
    expect(asWeakCalls).toEqual(['McpBridgeWebSocket.cpp', 'McpBridgeWebSocket.cpp']);
    const main = read('McpBridgeWebSocket.cpp');
    for (const start of ['void FMcpBridgeWebSocket::Connect()', 'void FMcpBridgeWebSocket::Listen()']) {
      const body = main.slice(main.indexOf(start), main.indexOf('FRunnableThread::Create', main.indexOf(start)));
      expect(body).toContain('WorkerSelf = AsWeak();');
    }
    expect(read('McpBridgeWebSocket.h')).toContain('TWeakPtr<FMcpBridgeWebSocket> WorkerSelf;');
  });

  it('tears a connection down once', () => {
    const main = read('McpBridgeWebSocket.cpp');
    const tearDown = main.slice(main.indexOf('void FMcpBridgeWebSocket::TearDown('));
    const guard = tearDown.indexOf('if (bTornDown.Exchange(true)) {');
    expect(guard).toBeGreaterThan(-1);
    expect(guard).toBeLessThan(tearDown.indexOf('SendCloseFrame('));
  });

  it('wakes a plain socket blocked in its read when the connection is closed from another thread', () => {
    const main = read('McpBridgeWebSocket.cpp');
    const close = main.slice(main.indexOf('void FMcpBridgeWebSocket::Close('));
    const workerBranch = close.slice(
      close.indexOf('if (bWorkerRunning && Thread'),
      close.indexOf('return;', close.indexOf('if (bWorkerRunning && Thread')),
    );
    expect(workerBranch).toContain('InterruptNativeSocket();');
    expect(workerBranch).toContain('FScopeLock Guard(&SendMutex);');
    expect(workerBranch).toContain('Socket->Shutdown(ESocketShutdownMode::ReadWrite);');
  });
});
