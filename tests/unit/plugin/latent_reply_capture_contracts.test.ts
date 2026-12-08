// A latent reply (RunLatentReply) runs at once in its own request's brackets, but one that comes due while another
// request runs waits for the editor's next tick and runs in brackets of its own. By then the callback that asked for it
// has returned, so the reply must own what it uses: a capture by reference would read a local, or the state of a ticker
// or async task, that has already gone.

import { readdirSync, readFileSync, statSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

const sources = (dir: string): string[] =>
  readdirSync(dir).flatMap((name) => {
    const path = join(dir, name);
    if (statSync(path).isDirectory()) return name === 'Intermediate' || name === 'Binaries' ? [] : sources(path);
    return name.endsWith('.cpp') || name.endsWith('.h') ? [path] : [];
  });

/** Block and line comments removed, so no comment can match a call. */
const read = (path: string): string =>
  readFileSync(path, 'utf8').replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');

describe('a latent reply owns what it uses', () => {
  const calls = sources('plugins').flatMap((path) =>
    [...read(path).matchAll(/RunLatentReply\([^;]*?\[([^\]]*)\]\s*\(/gu)].map((match) => ({ path, captures: match[1] })),
  );

  it('finds the latent replies', () => {
    expect(calls.length).toBeGreaterThanOrEqual(30);
  });

  it('captures nothing by reference', () => {
    const byReference = calls
      .filter(({ captures }) => captures.split(',').some((capture) => capture.trim().startsWith('&')))
      .map(({ path, captures }) => `${path}: [${captures.replace(/\s+/gu, ' ').trim()}]`);
    expect(byReference).toEqual([]);
  });
});
