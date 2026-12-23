import { describe, expect, it, vi } from 'vitest';

import { createToolCaller, toGatewayCall } from '../test-runner.mjs';

describe('test runner gateway adapter', () => {
  it('maps a direct tool call without mutating its arguments', () => {
    const args = {
      action: 'spawn_actor',
      params: {
        actorClass: '/Script/Engine.StaticMeshActor',
        name: 'NestedName',
      },
      name: 'FlatName',
      operation: 'Multiply',
      options: ['Primary', 'Fallback'],
      preview: true,
      savePolicy: 'save',
      timeoutMs: 12_000,
    };
    const original = structuredClone(args);

    expect(toGatewayCall('control_actor', args)).toEqual({
      name: 'unreal',
      arguments: {
        operation: 'execute',
        tool: 'control_actor',
        action: 'spawn_actor',
        params: {
          actorClass: '/Script/Engine.StaticMeshActor',
          name: 'FlatName',
          operation: 'Multiply',
          options: ['Primary', 'Fallback'],
        },
        options: {
          preview: true,
          savePolicy: 'save',
          timeoutMs: 12_000,
        },
      },
    });
    expect(args).toEqual(original);
  });

  it('adapts direct calls at the client boundary and nests the harness timeout', async () => {
    const callTool = vi.fn(async () => ({ structuredContent: { success: true } }));
    const callToolOnce = createToolCaller({ callTool });

    await callToolOnce(
      {
        name: 'control_actor',
        arguments: {
          action: 'spawn_actor',
          actorClass: '/Script/Engine.StaticMeshActor',
        },
      },
      5_000,
    );

    expect(callTool).toHaveBeenCalledOnce();
    expect(callTool).toHaveBeenCalledWith(
      {
        name: 'unreal',
        arguments: {
          operation: 'execute',
          tool: 'control_actor',
          action: 'spawn_actor',
          params: { actorClass: '/Script/Engine.StaticMeshActor' },
          options: { timeoutMs: 5_000 },
        },
      },
      { timeout: 5_000 },
    );
  });

  it('preserves an already-gateway execute call and its explicit timeout', async () => {
    const callTool = vi.fn(async () => ({ structuredContent: { success: true } }));
    const callToolOnce = createToolCaller({ callTool });
    const gatewayCall = {
      name: 'unreal',
      arguments: {
        operation: 'execute',
        tool: 'control_actor',
        action: 'spawn_actor',
        params: { actorClass: '/Script/Engine.StaticMeshActor' },
        options: { timeoutMs: 7_000 },
      },
    };

    await callToolOnce(gatewayCall);

    expect(callTool).toHaveBeenCalledWith(gatewayCall, { timeout: 7_000 });
  });

  it('clamps the configured harness timeout to the gateway option maximum', async () => {
    vi.stubEnv('UNREAL_MCP_TEST_CALL_TIMEOUT_MS', '900000');
    try {
      const callTool = vi.fn(async () => ({ structuredContent: { success: true } }));
      const callToolOnce = createToolCaller({ callTool });

      await callToolOnce({
        name: 'control_actor',
        arguments: { action: 'spawn_actor' },
      });

      expect(callTool).toHaveBeenCalledWith(
        {
          name: 'unreal',
          arguments: {
            operation: 'execute',
            tool: 'control_actor',
            action: 'spawn_actor',
            params: {},
            options: { timeoutMs: 600_000 },
          },
        },
        { timeout: 600_000 },
      );
    } finally {
      vi.unstubAllEnvs();
    }
  });

  it("attaches the consent the action's record demands unless the case sets its own (null sends none)", async () => {
    const callTool = vi.fn(async () => ({ structuredContent: { success: true } }));
    const callToolOnce = createToolCaller({ callTool });
    const consentSent = () => (callTool.mock.lastCall as unknown as [{ arguments: { consent?: unknown } }])[0].arguments.consent;

    await callToolOnce({ name: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'T' } }, 5_000);
    expect(consentSent()).toEqual({ capability: 'control_actor.delete', acknowledge: 'explicit' });

    await callToolOnce({ name: 'control_actor', arguments: { action: 'delete', actorName: 'A' }, consent: null }, 5_000);
    expect(consentSent()).toBeUndefined();

    await callToolOnce({ name: 'control_actor', arguments: { action: 'spawn_actor' } }, 5_000);
    expect(consentSent()).toBeUndefined();

    // A parameter that raises the consent, sent so that it asks and so that it does not.
    await callToolOnce({ name: 'manage_asset', arguments: { action: 'import', overwrite: true } }, 5_000);
    expect(consentSent()).toEqual({ capability: 'asset.import', acknowledge: 'explicit' });
    await callToolOnce({ name: 'manage_asset', arguments: { action: 'import', overwrite: false } }, 5_000);
    expect(consentSent()).toBeUndefined();
  });

  it('rejects a direct call that has no action selector', () => {
    expect(() => toGatewayCall('control_actor', { actorClass: '/Script/Engine.Actor' }))
      .toThrow(TypeError);
  });
});
