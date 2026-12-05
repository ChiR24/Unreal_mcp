// The proxy finds the editor where the project's Saved/MCP/endpoint.json says it listens (any port), and sends nothing,
// the capability token included, when the file says the editor closed. A local HTTP server stands in for the editor.
import { createServer, type IncomingMessage, type Server } from 'node:http';
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs';
import { type AddressInfo } from 'node:net';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { PassThrough } from 'node:stream';

import { afterEach, beforeEach, describe, expect, it } from 'vitest';

import { startNativeProxy } from '../../src/proxy/native-proxy.js';

let folder = '';
let server: Server | undefined;
const saved = { url: process.env.UNREAL_MCP_URL, project: process.env.UE_PROJECT_PATH };
beforeEach(() => {
  folder = mkdtempSync(join(tmpdir(), 'ew-endpoint-'));
  delete process.env.UNREAL_MCP_URL;
  writeFileSync(join(folder, 'Game.uproject'), '{}');
  process.env.UE_PROJECT_PATH = join(folder, 'Game.uproject');
});
afterEach(async () => {
  await new Promise<void>((done) => (server ? server.close(() => done()) : done()));
  server = undefined;
  if (saved.url === undefined) delete process.env.UNREAL_MCP_URL; else process.env.UNREAL_MCP_URL = saved.url;
  if (saved.project === undefined) delete process.env.UE_PROJECT_PATH; else process.env.UE_PROJECT_PATH = saved.project;
  rmSync(folder, { recursive: true, force: true });
});

const body = (req: IncomingMessage): Promise<string> => new Promise((done) => {
  let text = '';
  req.on('data', (chunk: Buffer) => { text += chunk.toString(); });
  req.on('end', () => done(text));
});

const endpoint = (port: number, state: 'listening' | 'closed_cleanly'): void => {
  mkdirSync(join(folder, 'Saved', 'MCP'), { recursive: true });
  writeFileSync(join(folder, 'Saved', 'MCP', 'endpoint.json'), JSON.stringify({ pid: process.pid, port, state }));
};

const call = async (): Promise<string> => {
  const input = new PassThrough();
  const output = new PassThrough();
  const proxy = startNativeProxy({ cacheFile: join(folder, 'cache.json'), input, output, token: async () => 'a'.repeat(64) });
  const answered = new Promise<string>((done) => {
    let text = '';
    output.on('data', (chunk: Buffer) => { text += chunk.toString(); if (text.includes('"id":2')) done(text); });
  });
  input.write(`${JSON.stringify({ jsonrpc: '2.0', id: 2, method: 'tools/call', params: { name: 'x', arguments: {} } })}\n`);
  const text = await answered;
  await proxy.close();
  return text;
};

describe('endpoint discovery', () => {
  it('sends to the port endpoint.json names, and nothing once it says the editor closed', async () => {
    const tokens: Array<string | undefined> = [];
    const listening = createServer((req, res) => {
      void body(req).then((text) => {
        tokens.push(req.headers['x-mcp-capability-token'] as string | undefined);
        if (req.method === 'DELETE') { res.writeHead(200).end(); return; }
        const message = JSON.parse(text) as { id?: unknown; method?: string };
        if (message.id === undefined) { res.writeHead(202).end(); return; }
        const result = message.method === 'initialize'
          ? { protocolVersion: '2025-06-18', capabilities: { tools: {} }, serverInfo: { name: 'fake', version: '1' } }
          : { content: [{ type: 'text', text: 'reached' }] };
        res.writeHead(200, { 'Content-Type': 'application/json', 'Mcp-Session-Id': 's' })
          .end(JSON.stringify({ jsonrpc: '2.0', id: message.id, result }));
      });
    });
    server = listening;
    await new Promise<void>((done) => listening.listen(0, '127.0.0.1', () => done()));
    const port = (listening.address() as AddressInfo).port;

    endpoint(port, 'listening');
    expect(await call()).toContain('reached');
    const sent = tokens.length;
    expect(sent).toBeGreaterThan(0);

    endpoint(port, 'closed_cleanly');
    expect(await call()).toContain('NOT_CONNECTED');
    expect(tokens.length).toBe(sent);
  });
});
