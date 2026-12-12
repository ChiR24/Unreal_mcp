import { readdirSync, readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

import { sliceBetween } from './plugin-contract-fixtures.js';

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
      expect(sliceBetween(main, start, 'FRunnableThread::Create')).toContain('WorkerSelf = AsWeak();');
    }
    expect(read('McpBridgeWebSocket.h')).toContain('TWeakPtr<FMcpBridgeWebSocket> WorkerSelf;');
  });

  it('tears a connection down once', () => {
    const tearDown = sliceBetween(
      read('McpBridgeWebSocket.cpp'),
      'void FMcpBridgeWebSocket::TearDown(',
      'SendCloseFrame(',
    );
    expect(tearDown).toContain('if (bTornDown.Exchange(true)) {');
  });

  it('wakes a worker blocked in its read when the connection is closed from another thread', () => {
    const close = sliceBetween(read('McpBridgeWebSocket.cpp'), 'void FMcpBridgeWebSocket::Close(', '\n}\n');
    const workerBranch = sliceBetween(close, 'if (bWorkerRunning && Thread', 'return;');
    // Both wake-ups go under SendMutex, the lock TLS takes the OS socket over under.
    const lock = workerBranch.indexOf('FScopeLock Guard(&SendMutex);');
    expect(lock).toBeGreaterThan(-1);
    expect(workerBranch.indexOf('InterruptNativeSocket();')).toBeGreaterThan(lock);
    expect(workerBranch.indexOf('Socket->Shutdown(ESocketShutdownMode::ReadWrite);')).toBeGreaterThan(lock);
  });

  it('hands the OS socket over to TLS under the lock a closing thread shuts it down under', () => {
    const establish = sliceBetween(
      read('McpBridgeWebSocketTls.cpp'),
      'bool FMcpBridgeWebSocket::EstablishTls()',
      'SslHandle = SSL_new(',
    );
    const lock = establish.indexOf('FScopeLock Guard(&SendMutex);');
    expect(lock).toBeGreaterThan(-1);
    const handOver = establish.slice(lock, establish.indexOf('}', lock));
    for (const step of [
      'NativeSocketHandle = Socket->ReleaseNativeSocket();',
      'DestroySocket(Socket);',
      'Socket = nullptr;',
    ]) {
      expect(handOver).toContain(step);
    }
  });
});
