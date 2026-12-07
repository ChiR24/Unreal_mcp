// When the connection to the editor breaks and endpoint.json then names another port (the editor restarted), the proxy
// sends the call to the new port only when the old editor never took it (connection refused) or the call changes
// nothing; a call that may have run is answered as such instead of being run twice. Local HTTP servers stand in for
// the editor before and after its restart.
import { createServer, type IncomingMessage, type Server } from 'node:http';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { type AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { PassThrough } from 'node:stream';

import { afterEach, beforeEach, describe, expect, it } from 'vitest';

import { resendable, startNativeProxy } from '../../src/proxy/native-proxy.js';

const execute = { method: 'tools/call', params: { name: 'unreal', arguments: { operation: 'execute', capability: 'control_actor.spawn' } } };
const describeCall = { method: 'tools/call', params: { name: 'unreal', arguments: { operation: 'describe', capability: 'control_actor.spawn' } } };

describe('resendable', () => {
  it('sends again a call the old editor refused the connection for, whatever it is', () => {
    expect(resendable(execute, Object.assign(new Error('refused'), { code: 'ECONNREFUSED' }))).toBe(true);
  });
  it('sends again a read after a broken connection, and not a call that may have run', () => {
    const reset = Object.assign(new Error('socket hang up'), { code: 'ECONNRESET' });
    expect(resendable(describeCall, reset)).toBe(true);
    expect(resendable({ method: 'tools/list' }, reset)).toBe(true);
    expect(resendable(execute, reset)).toBe(false);
    expect(resendable({ method: 'tools/call', params: { arguments: { operation: 'configure' } } }, reset)).toBe(false);
  });
});

let folder = '';
const servers: Server[] = [];
const saved = { url: process.env.UNREAL_MCP_URL, project: process.env.UE_PROJECT_PATH };
beforeEach(() => {
  folder = mkdtempSync(join(tmpdir(), 'ew-resend-'));
  delete process.env.UNREAL_MCP_URL;
  writeFileSync(join(folder, 'Game.uproject'), '{}');
  process.env.UE_PROJECT_PATH = join(folder, 'Game.uproject');
});
afterEach(async () => {
  await Promise.all(servers.splice(0).map((each) => new Promise<void>((done) => { each.closeAllConnections(); each.close(() => done()); })));
  if (saved.url === undefined) delete process.env.UNREAL_MCP_URL; else process.env.UNREAL_MCP_URL = saved.url;
  if (saved.project === undefined) delete process.env.UE_PROJECT_PATH; else process.env.UE_PROJECT_PATH = saved.project;
  rmSync(folder, { recursive: true, force: true });
});

const body = (req: IncomingMessage): Promise<string> => new Promise((done) => {
  let text = '';
  req.on('data', (chunk: Buffer) => { text += chunk.toString(); });
  req.on('end', () => done(text));
});

const endpoint = (port: number): void => {
  mkdirSync(join(folder, 'Saved', 'MCP'), { recursive: true });
  writeFileSync(join(folder, 'Saved', 'MCP', 'endpoint.json'), JSON.stringify({ pid: process.pid, port, state: 'listening' }));
};

// A stand-in editor: answers initialize and notifications; onCall decides what a tools/call gets.
const editor = async (onCall: (req: IncomingMessage, answer: (text: string) => void) => void): Promise<number> => {
  const server = createServer((req, res) => {
    void body(req).then((text) => {
      if (req.method === 'DELETE') { res.writeHead(200).end(); return; }
      const message = JSON.parse(text) as { id?: unknown; method?: string };
      if (message.id === undefined) { res.writeHead(202).end(); return; }
      const reply = (result: unknown): void => {
        res.writeHead(200, { 'Content-Type': 'application/json', 'Mcp-Session-Id': 's' }).end(JSON.stringify({ jsonrpc: '2.0', id: message.id, result }));
      };
      if (message.method === 'initialize') {
        reply({ protocolVersion: '2025-06-18', capabilities: { tools: {} }, serverInfo: { name: 'fake', version: '1' } });
      } else if (message.method === 'tools/call') {
        onCall(req, (answer) => reply({ content: [{ type: 'text', text: answer }] }));
      } else {
        reply({});
      }
    });
  });
  servers.push(server);
  await new Promise<void>((done) => server.listen(0, '127.0.0.1', () => done()));
  return (server.address() as AddressInfo).port;
};

const call = async (message: Record<string, unknown>): Promise<string> => {
  const input = new PassThrough();
  const output = new PassThrough();
  const proxy = startNativeProxy({ cacheFile: join(folder, 'cache.json'), input, output, token: async () => 'a'.repeat(64) });
  const answered = new Promise<string>((done) => {
    let text = '';
    output.on('data', (chunk: Buffer) => { text += chunk.toString(); if (text.includes('"id":2')) done(text); });
  });
  input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 2, ...message })}\n`);
  const text = await answered;
  await proxy.close();
  return text;
};

describe('a call whose connection broke after it was sent, the editor then on another port', () => {
  it('is not sent again when it may have run, and is when it reads', async () => {
    let reachedAfter = 0;
    const after = await editor((_req, answer) => { reachedAfter += 1; answer('reached the new editor'); });
    // The old editor takes the call, then dies before answering, and the new one is listening elsewhere.
    const before = await editor((req) => { endpoint(after); req.socket.destroy(); });

    endpoint(before);
    const text = await call(execute);
    expect(text).toContain('may have run');
    expect(reachedAfter).toBe(0);

    endpoint(before);
    expect(await call(describeCall)).toContain('reached the new editor');
    expect(reachedAfter).toBe(1);
  });
});
