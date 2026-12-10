// The editor's per-client rate limit refuses a call before it runs (HTTP 429, RATE_LIMITED, retryAfterSeconds): the
// proxy waits as asked and sends it again, up to five times and a minute in all; a 429 for the session limit, or one
// without a wait, is handed back. How the proxy waits in front of a real editor is proved live, not here.
import { describe, expect, it } from 'vitest';

import { rateLimitRetry, rateLimitWait } from '../../src/proxy/native-proxy.js';

const refused = (data: Record<string, unknown> | undefined, status = 429) =>
  ({ status, text: '', upstream: 'http://127.0.0.1:3000/mcp', reply: { jsonrpc: '2.0', id: 1, error: { code: -32029, message: 'limit', ...(data ? { data } : {}) } } });
const limited = (seconds: number) => refused({ errorCode: 'RATE_LIMITED', retryAfterSeconds: seconds });

describe('rate limit wait', () => {
  it('waits the seconds a RATE_LIMITED refusal asks for', () => {
    expect(rateLimitWait(limited(12))).toBe(12);
  });
  it('hands back a session-limit 429, a refusal with no or an unbounded wait, and any other status', () => {
    expect(rateLimitWait(refused(undefined))).toBeUndefined();
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED' }))).toBeUndefined();
    expect(rateLimitWait(limited(3600))).toBeUndefined();
    expect(rateLimitWait(refused({ errorCode: 'RATE_LIMITED', retryAfterSeconds: 5 }, 200))).toBeUndefined();
  });
});

describe('sending a refused call again', () => {
  it('waits again while the waits stay within a minute in all', () => {
    expect(rateLimitRetry(limited(40), 0, 0)).toBe(40);
    expect(rateLimitRetry(limited(20), 1, 40)).toBe(20);
  });
  it('hands the refusal to the client once another wait would pass the minute', () => {
    expect(rateLimitRetry(limited(40), 1, 40)).toBeUndefined();
  });
  it('hands it back after five sends again, however short the waits', () => {
    expect(rateLimitRetry(limited(1), 4, 4)).toBe(1);
    expect(rateLimitRetry(limited(1), 5, 5)).toBeUndefined();
  });
  it('hands back what is no rate limit refusal at all', () => {
    expect(rateLimitRetry(refused(undefined), 0, 0)).toBeUndefined();
  });
});
