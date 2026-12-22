// Every local sessionless client of a token is served on one session, so the cap on one session's open calls gave five
// clients four calls between them. The overall cap holds them; a remote app keeps one session's share.

import { readFileSync } from 'node:fs';

import { expect, it } from 'vitest';

it('the cap on one session leaves out the session local clients share', () => {
  const source = readFileSync('plugins/EngineWire/Source/EngineWire/Private/MCP/Transport/Methods/McpNativeTransportGatewayStream.cpp', 'utf8');
  expect(source).toContain('const bool bSharedSession = Conn->bModern && !Caller.bRemote;');
  expect(source).toContain('AdmitCall(SSEConnections.Num(), bSharedSession ? 0 : SessionPendingCount, RemotePendingCount, bRemoteCaller,');
});
