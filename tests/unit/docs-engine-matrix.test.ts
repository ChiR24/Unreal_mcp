// The engine build and test matrix was measured once, with no evidence file kept, against a commit this repository's
// history does not hold. The docs say when it was measured and that it was not re-run, and never present it as a
// result for the current tree.
import { readFileSync } from 'node:fs';
import { resolve } from 'node:path';

import { describe, expect, it } from 'vitest';

const read = (path: string): string => readFileSync(resolve(process.cwd(), path), 'utf8');

describe('engine matrix claims', () => {
  it('marks the matrix with the day it was measured, and says it was not re-run', () => {
    const evidence = read('docs/performance-and-evidence.md');
    const section = evidence.slice(evidence.indexOf('## Engine support and certification'), evidence.indexOf('## Catalog determinism'));
    expect(section).toContain('measured on 2026-11-22');
    expect(section).toContain('not been re-run since');
    expect(section.indexOf('not been re-run since')).toBeLessThan(section.indexOf('| Engine |'));
  });

  it('does not tell clients the current plugin builds and passes on every engine', () => {
    const guide = read('docs/gateway-client-guide.md');
    expect(guide).not.toMatch(/builds and passes its automation tests on all/u);
    expect(guide).toContain('has not been re-run on the current tree');
  });
});
