// When the connection to the editor breaks and endpoint.json then names another port (the editor restarted), the proxy
// sends the call to the new port only when the old editor never took it (connection refused) or the call changes
// nothing; a call that may have run is answered as such instead of being run twice. This is the choice it makes.
import { describe, expect, it } from 'vitest';

import { outcomeUnknownText, resendable } from '../../src/proxy/native-proxy.js';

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

describe('the answer to a call that may have run', () => {
  const said = 'the call may have run before it stopped, so it was not sent again';
  it('says where the next call goes when the new editor listens, and not that none is connected', () => {
    const text = outcomeUnknownText('ECONNRESET', { upstream: 'http://127.0.0.1:3001/mcp', port: '3001', inflight: [] });
    expect(text).toContain(said);
    expect(text).toContain('The next call goes to the editor at http://127.0.0.1:3001/mcp.');
    expect(text).not.toContain('NOT_CONNECTED');
  });
  it('says why nothing answers when the new editor is gone too', () => {
    const file = { pid: 4242, port: 3001, state: 'closed_cleanly' as const };
    const text = outcomeUnknownText('ECONNRESET', { port: '3001', file, state: 'editor_closed', inflight: [] });
    expect(text).toContain(said);
    expect(text).toContain('NOT_CONNECTED:');
  });
});
