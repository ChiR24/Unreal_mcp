// options.maxReplyChars is a ceiling on what the caller reads. A list was paged for the size of fields options.select had
// left out; and a call that changed something is answered without its largest fields rather than refused, where a picture,
// which rides in its own content block, would have been the first to go.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (path: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/MCP/${path}`, 'utf8').replace(/\r\n/gu, '\n');
const receipt = read('Gateway/McpNativeGatewayExecuteReceiptBuild.cpp');

describe('a reply under options.maxReplyChars', () => {
  it('is measured as select and omit leave it', () => {
    expect(receipt).toContain('const bool bFitsAsRead = ReadChars >= 0 && ReadChars <= ReadLimit;');
    expect(receipt).toContain('if (!bFitsAsRead) Published = McpExecuteBudget::DropExtras(Published, OutputSchema, Ceiling, Cuts);');
  });

  it('keeps a picture when its largest fields are left out', () => {
    const largest = read('Execute/Request/McpExecuteBudget.cpp').split('bool DropLargest(')[1] ?? '';
    expect(largest).toMatch(/TArray<FString> Kept = \{[^}]*TEXT\("imageBase64"\)\};/u);
  });
});
