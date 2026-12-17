// The search models ship inside the plugin: their weights must reach every checkout byte for byte, and each model
// carries its licence's full text beside it.
import { execFileSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

const search = 'plugins/EngineWire/Resources/Search';

describe('search model files', () => {
  it('marks the weights binary, so no end-of-line conversion or text diff touches them', () => {
    const files = [`${search}/bge-small-en-v1.5/model.ewq8`, `${search}/ms-marco-MiniLM-L-6-v2/model.ewq8`, `${search}/ms-marco-MiniLM-L-6-v2/head.ewh`];
    const attributes = execFileSync('git', ['check-attr', 'text', 'diff', 'merge', '--', ...files], { encoding: 'utf8' });
    for (const file of files) {
      expect(attributes).toContain(`${file}: text: unset`);
      expect(attributes).toContain(`${file}: diff: unset`);
    }
  });

  it('carries the full licence text beside each model', () => {
    const apache = readFileSync(resolve(`${search}/ms-marco-MiniLM-L-6-v2/LICENSE`), 'utf8');
    expect(apache).toContain('Apache License');
    expect(apache).toContain('TERMS AND CONDITIONS FOR USE, REPRODUCTION, AND DISTRIBUTION');
    expect(apache).toContain('END OF TERMS AND CONDITIONS');
    // a Windows checkout holds the text files with CRLF line endings
    const mit = readFileSync(resolve(`${search}/bge-small-en-v1.5/LICENSE`), 'utf8').replace(/\r\n/gu, '\n');
    expect(mit).toMatch(/^MIT License\n\nCopyright \(c\) BAAI\n/u);
    expect(mit).toContain('The above copyright notice and this permission notice shall be included in all');
  });
});
