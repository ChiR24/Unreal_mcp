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
    // The TLS socket is woken before any lock: a write waiting on a peer that stopped reading holds SendMutex.
    const lock = close.indexOf('FScopeLock Guard(&SendMutex);');
    expect(lock).toBeGreaterThan(-1);
    expect(close.indexOf('InterruptNativeSocket();')).toBeLessThan(lock);
    // Whether the worker owns the socket is decided under SendMutex, the lock Connect marks it under and TLS takes the
    // OS socket over under; both wake-ups go under it too.
    const workerBranch = sliceBetween(close.slice(lock), 'if (bWorkerOwnsSocket', 'return;');
    expect(workerBranch).toContain('InterruptNativeSocket();');
    expect(workerBranch).toContain('Socket->Shutdown(ESocketShutdownMode::ReadWrite);');
    const connect = sliceBetween(read('McpBridgeWebSocket.cpp'), 'void FMcpBridgeWebSocket::Connect()', 'FRunnableThread::Create');
    const marked = sliceBetween(connect, 'FScopeLock Guard(&SendMutex);', 'bWorkerOwnsSocket = true;');
    expect(marked).toContain('if (bCloseStarted) {');
  });

  it('hands the OS socket over to TLS under the lock a closing thread shuts it down under', () => {
    const establish = sliceBetween(
      read('McpBridgeWebSocketTls.cpp'),
      'bool FMcpBridgeWebSocket::EstablishTls()',
      'SSL *Handshake = SSL_new(',
    );
    const lock = establish.indexOf('FScopeLock Guard(&SendMutex);');
    expect(lock).toBeGreaterThan(-1);
    const handOver = sliceBetween(establish.slice(lock), 'FScopeLock Guard(&SendMutex);', 'Socket = nullptr;');
    // The socket is looked at again under the lock, and goes non-blocking before OpenSSL gets it.
    for (const step of [
      'if (!Socket || !Socket->SetNonBlocking(true)) {',
      'NativeSocketHandle = Socket->ReleaseNativeSocket();',
      'DestroySocket(Socket);',
    ]) {
      expect(handOver).toContain(step);
    }
  });

  it('uses the TLS state from one thread at a time, and never waits on the socket while it holds it', () => {
    const rawIo = read('McpBridgeWebSocketRawIO.cpp');
    for (const call of ['SSL_write(SslHandle', 'SSL_read(SslHandle']) {
      const at = rawIo.indexOf(call);
      expect(at).toBeGreaterThan(-1);
      const before = rawIo.slice(0, at);
      expect(before.lastIndexOf('FScopeLock SslGuard(&SslMutex);')).toBeGreaterThan(before.lastIndexOf('}'));
    }
    const recv = sliceBetween(rawIo, 'bool FMcpBridgeWebSocket::RecvRaw(', '\n}\n');
    expect(recv.indexOf('WaitNativeSocket(')).toBeGreaterThan(recv.indexOf('FScopeLock SslGuard(&SslMutex);'));
    // The handshake runs on an SSL object of its own, published under both locks once it completes.
    const tls = read('McpBridgeWebSocketTls.cpp');
    const publish = sliceBetween(tls, 'FScopeLock SslGuard(&SslMutex);', 'return true;');
    expect(publish).toContain('SslHandle = Handshake;');
  });

  it('bounds every write on a peer that stopped reading, under TLS as on a plain socket', () => {
    const send = read('McpBridgeWebSocketFrameSend.cpp');
    const frame = sliceBetween(send, 'bool FMcpBridgeWebSocket::SendFrame(', '\n}\n');
    expect(frame.indexOf('WaitToSend()')).toBeGreaterThan(-1);
    expect(frame.indexOf('WaitToSend()')).toBeLessThan(frame.indexOf('SendRaw('));
    const wait = sliceBetween(send, 'int32 FMcpBridgeWebSocket::WaitToSend()', '\n}\n');
    expect(wait).toContain('constexpr double Seconds = 2.0;');
    expect(wait).toContain('WaitNativeSocket(!bTlsSendWantsRead, Seconds)');
  });
});
