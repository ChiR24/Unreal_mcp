// A schema refusal names its parameter by a JSON pointer ("/edit is not an allowed value"). Sent by the gateway it
// reaches the caller as written, but inside another handler's failed reply (a script's step, a replayed audit) the
// message is searched for host paths and the pointer was taken for one: the reply read "[path redacted] is not an
// allowed value", with the parameter it was about gone. Those replies now name the parameter instead.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a refusal worded inside another handler\'s reply', () => {
  it('names the parameter its pointer is for, dots for the steps of a nested one', () => {
    const receipt = read('MCP/Execute/McpNativeGatewayReceipt.cpp');
    const helper = receipt.slice(receipt.indexOf('FString McpRefusalMessageForReply('), receipt.indexOf('bool McpReceiptSucceeded('));
    expect(helper).toContain('FString Message = McpReceiptMessage(Refusal);');
    expect(helper).toContain('Refusal->TryGetObjectField(TEXT("typedError"), Typed)');
    expect(helper).toContain('(*Typed)->TryGetStringField(TEXT("pointer"), Pointer)');
    // The root ("/") names no parameter and is not read as a path.
    expect(helper).toContain('Pointer.Len() > 1');
    expect(helper).toContain('TEXT("\'") + Pointer.Mid(1).Replace(TEXT("/"), TEXT(".")) + TEXT("\'")');
    // As a word of its own: a value the refusal echoes may end in the same letters.
    expect(helper).toContain('if ((At == 0 || Message[At - 1] == TEXT(\' \')) && (End == Message.Len() || Message[End] == TEXT(\' \')))');
  });

  it('is where a script step and a replayed audit take a refusal\'s words from', () => {
    expect(read('Domains/Scripts/McpScriptCall.cpp')).toContain('Step.Message = McpRefusalMessageForReply(Refusal);');
    expect(read('Domains/SystemControl/Reprove/McpReproveRun.cpp')).toContain('return McpRefusalMessageForReply(Refusal);');
    for (const file of ['Domains/Scripts/McpScriptCall.cpp', 'Domains/SystemControl/Reprove/McpReproveRun.cpp']) {
      expect(read(file)).not.toContain('McpReceiptMessage(Refusal)');
    }
  });

  it('is held to the path search by a test in the plugin', () => {
    const test = read('Domains/Scripts/McpScriptRefusalTests.cpp');
    expect(test).toContain('"EngineWire.Scripts.RefusalNamesParameter"');
    expect(test).toContain('SanitizeEngineErrorForResponse(Named), Named');
  });
});
