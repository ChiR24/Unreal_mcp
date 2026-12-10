// An editor that refuses the proxy's capability token (HTTP 401) is running: the call is answered TOKEN_REFUSED with the
// token this server sent, where it came from and what to change, not NOT_CONNECTED. This is that answer for each place
// the token can come from; the refusal itself is checked against the real editor.
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';

import { afterEach, beforeEach, describe, expect, it } from 'vitest';

import { tokenRefusedText } from '../../src/proxy/native-proxy.js';

const LOCAL = 'http://127.0.0.1:3000/mcp';
const ANSWER = 'HTTP 401: Invalid capability token';
let folder = '';
const saved = {
  project: process.env.UE_PROJECT_PATH,
  token: process.env.MCP_AUTOMATION_CAPABILITY_TOKEN,
  remote: process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN,
};
beforeEach(() => {
  folder = mkdtempSync(join(tmpdir(), 'ew-token-'));
  delete process.env.UE_PROJECT_PATH;
  delete process.env.MCP_AUTOMATION_CAPABILITY_TOKEN;
  delete process.env.UNREAL_MCP_ALLOW_REMOTE_TOKEN;
});
afterEach(() => {
  rmSync(folder, { recursive: true, force: true });
  for (const [key, value] of [
    ['UE_PROJECT_PATH', saved.project],
    ['MCP_AUTOMATION_CAPABILITY_TOKEN', saved.token],
    ['UNREAL_MCP_ALLOW_REMOTE_TOKEN', saved.remote],
  ] as const) {
    if (value === undefined) delete process.env[key]; else process.env[key] = value;
  }
});

describe('the answer to a refused capability token', () => {
  it('says the editor runs, what it answered, and that UE_PROJECT_PATH is not set, when no token was found', async () => {
    const text = await tokenRefusedText(LOCAL, ANSWER);
    expect(text).toMatch(/^TOKEN_REFUSED: the Unreal Editor at http:\/\/127\.0\.0\.1:3000\/mcp is running/u);
    expect(text).toContain(ANSWER);
    expect(text).toContain('It sent no token: UE_PROJECT_PATH is not set');
    expect(text).not.toContain('NOT_CONNECTED');
  });

  it('names the token file it read, when that file is missing or its token is refused', async () => {
    process.env.UE_PROJECT_PATH = join(folder, 'Other.uproject');
    const file = join(folder, 'Saved', 'MCP', 'capability-token');
    expect(await tokenRefusedText(LOCAL, ANSWER)).toContain(`It sent no token: ${file} is missing or holds no token`);
    mkdirSync(join(folder, 'Saved', 'MCP'), { recursive: true });
    writeFileSync(file, 'b'.repeat(64));
    const wrong = await tokenRefusedText(LOCAL, ANSWER);
    expect(wrong).toContain(`It sent the token in ${file}, which this editor does not accept`);
    expect(wrong).toContain('UE_PROJECT_PATH may name another project');
  });

  it('names MCP_AUTOMATION_CAPABILITY_TOKEN when that was sent', async () => {
    process.env.MCP_AUTOMATION_CAPABILITY_TOKEN = 'b'.repeat(64);
    expect(await tokenRefusedText(LOCAL, ANSWER)).toContain(
      'It sent MCP_AUTOMATION_CAPABILITY_TOKEN, which is neither this editor\'s token nor one of its scoped tokens');
  });

  it('says a token handed to this server is refused, and that none goes to another machine unless allowed', async () => {
    expect(await tokenRefusedText(LOCAL, ANSWER, true)).toContain('The token this server was given is not one this editor accepts.');
    const remote = await tokenRefusedText('http://10.0.0.5:3000/mcp', ANSWER);
    expect(remote).toContain('No token was sent: http://10.0.0.5:3000/mcp is not this machine');
    expect(remote).toContain('UNREAL_MCP_ALLOW_REMOTE_TOKEN=1');
  });
});
