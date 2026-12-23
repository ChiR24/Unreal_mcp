// Every local sessionless client of a token is served on one session, so the cap on one session's open calls gave five
// clients four calls between them. The overall cap holds them; a remote app keeps one session's share. A call that waits
// for Play to end counts for neither: sixteen of them refused even the stop of that Play.

import { readFileSync } from 'node:fs';

import { expect, it } from 'vitest';

it('the cap on one session leaves out the session local clients share', () => {
  const source = readFileSync('plugins/EngineWire/Source/EngineWire/Private/MCP/Transport/Methods/McpNativeTransportGatewayStream.cpp', 'utf8');
  expect(source).toContain('const bool bSharedSession = Conn->bModern && !Caller.bRemote;');
  expect(source).toContain('AdmitCall(OpenCount, bSharedSession ? 0 : SessionPendingCount, RemotePendingCount, bRemoteCaller,');
  expect(source).toMatch(/if \(!bRemoteCall && McpPlaySession::RunsAfterPlay\(Entry\.Key\)\)\s*\{\s*continue;\s*\}\s*\+\+OpenCount;/u);
});
