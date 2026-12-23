// A picture rides in a reply as its own image content block (MCP/Protocol/McpJsonRpcImageContent.cpp). Three things kept
// it from arriving, or broke the reply it rode in:
// - a describe's example holds the text block's placeholder under imageBase64, and that was sent as an image block: a
//   client refuses the whole reply over an image that does not decode, so the contract could not be read at all;
// - options.maxReplyChars counted the base64 against the caller's ceiling and cut it like any long string;
// - options.select dropped it unless the caller named imageBase64, with no word of it.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

import { OBSERVED_EXAMPLES } from '../../../src/tools/catalog/capabilities/records/examples/observed-examples.generated.js';

const read = (path: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/MCP/${path}`, 'utf8').replace(/\r\n/gu, '\n');

const isBase64 = (text: string): boolean => text.length > 0 && text.length % 4 === 0 && /^[A-Za-z0-9+/]+={0,2}$/u.test(text);

describe('a picture in a reply', () => {
  it('is what examples hold a placeholder for', () => {
    const held = Object.values(OBSERVED_EXAMPLES)
      .flat()
      .map((example) => example.output.imageBase64)
      .filter((value): value is string => typeof value === 'string');
    expect(held.length).toBeGreaterThan(0);
    expect(held.filter(isBase64)).toEqual([]);
  });

  it('becomes an image block only when its text is base64', () => {
    const source = read('Protocol/McpJsonRpcImageContent.cpp');
    expect(source).toContain('TryGetStringField(TEXT("imageBase64"), Probe) && IsPictureData(Probe)');
    expect(source).not.toContain('TryGetStringField(TEXT("imageBase64"), Probe) && !Probe.IsEmpty()');
  });

  it('is not counted against options.maxReplyChars, and never cut by it', () => {
    expect(read('Execute/Request/McpExecuteBudget.cpp')).toContain('Key == TEXT("imageBase64") ? Pair.Value');
    const build = read('Gateway/McpNativeGatewayExecuteReceiptBuild.cpp');
    expect(build).toContain('const int32 Ceiling = Budget > 0 && Budget < McpReplyCharBudget ? ResultCharBudget - McpReplyCharBudget + Budget : ResultCharBudget;');
    expect(build).toContain('McpExecuteBudget::CutStrings(Published, ResultCharBudget, Cuts, Page)');
    expect(build).not.toContain('McpExecuteBudget::CutStrings(Published, Budget, Cuts)');
  });

  it('stays under options.select, and goes only when omit names it', () => {
    const apply = read('Execute/Request/McpExecuteSelect.cpp');
    const select = apply.indexOf('KeepPicture(Data, Shaped->AsObject())');
    expect(select).toBeGreaterThan(apply.indexOf('Pick(Shaped, *BuildTrie(Selected), Matched)'));
    expect(select).toBeLessThan(apply.indexOf('Prune(Shaped, *BuildTrie(Omitted), Matched)'));
  });
});
