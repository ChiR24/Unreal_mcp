// Every listener of the plugin takes its port through McpBindAlone (Private/Transport/McpListenPort.cpp). With SO_REUSEADDR
// set on Windows a second editor took a port in use: both said they had started, and a call landed in either, in another
// project's editor too. EngineWire.Transport.PortAlone proves the behaviour; this fails when a listener goes around it.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

import { productSources } from './plugin-contract-fixtures.js';

const code = (file: string): string => readFileSync(`plugins/${file}`, 'utf8').replace(/\r\n/gu, '\n').replace(/^[ \t]*\/\/.*$/gmu, '');
const HOME = 'EngineWire/Source/EngineWire/Private/Transport/McpListenPort.cpp';

describe('a port is taken for one editor alone', () => {
  const sources = productSources().map((file) => file.replaceAll('\\', '/'));

  it('reuses an address in one place only, and never on Windows', () => {
    const reusing = sources.filter((file) => /SetReuseAddr\(/u.test(code(file)));
    expect(reusing).toHaveLength(1);
    expect(reusing[0]).toContain(HOME);
    expect(code(reusing[0] ?? '')).toMatch(/#if !PLATFORM_WINDOWS\n[\s\S]*?if \(McpPortTaken\(Sockets, Address\)\)[\s\S]*?SetReuseAddr\(true\);\n#endif/u);
  });

  it('binds every listener of the editor plugin through it', () => {
    const listening = sources.filter((file) => file.startsWith('EngineWire/') && /->Listen\(/u.test(code(file)) && /CreateSocket\(/u.test(code(file)));
    expect(listening.length).toBeGreaterThanOrEqual(3);
    for (const file of listening) {
      expect(code(file), file).toMatch(/McpBindAlone\(/u);
      expect(code(file), file).not.toMatch(/->Bind\(/u);
    }
  });

  it('tries a taken port again for half a minute only, and says whose it may be', () => {
    const life = code(sources.find((file) => file.endsWith('EngineWireSubsystemLifecycle.cpp')) ?? '');
    expect(life).toMatch(/if \(bTaken\)\s*\{\s*RetryNative\(NativePort, 6\);/u);
    expect(life).toContain('another program listens there, most likely another editor');
  });

  // Every try makes new listeners. Kept, two dead ones more stayed every five seconds beside an editor that had their ports,
  // with four errors in the log, for as long as the second editor ran. EngineWire.Transport.ListenerRetry proves the rest.
  it('drops a WebSocket listener that did not open, and tries for half a minute only as well', () => {
    const events = code(sources.find((file) => file.endsWith('McpConnectionManagerSocketEvents.cpp')) ?? '');
    const failed = events.slice(events.indexOf('::HandleServerConnectionError('), events.indexOf('::HandleClosed('));
    expect(failed).toContain('ForgetSocket(Socket);');
    expect(failed).toMatch(/if \(bReconnectEnabled && Now - ListenFailingSince < 30\.0\) \{[\s\S]*?TimeUntilReconnect = AutoReconnectDelaySeconds;\s*return;\s*\}/u);
    expect(events.slice(0, events.indexOf('::HandleClientConnected('))).toMatch(/IsListening\(\)\) \{\s*ListenFailingSince = 0\.0;/u);
  });
});
