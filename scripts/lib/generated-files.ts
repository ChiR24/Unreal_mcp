// scripts/lib/generated-files.ts
// Write the committed generated files, or report the ones that drifted. A
// failed or partial write is fixed by rerunning the generator.

import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname } from 'node:path';

export type GeneratedTarget = readonly [path: string, content: string];

const upToDate = ([path, content]: GeneratedTarget): boolean =>
  existsSync(path) && readFileSync(path, 'utf8') === content;

/** Writes each target whose content changed (unchanged files keep their mtime, so UBT skips them). */
export function writeGeneratedFiles(targets: readonly GeneratedTarget[]): void {
  for (const target of targets) {
    if (upToDate(target)) continue;
    mkdirSync(dirname(target[0]), { recursive: true });
    writeFileSync(target[0], target[1]);
  }
}

/**
 * Generated files the repository does not track (.gitignore): only the TypeScript tooling and tests read them, the
 * published server does not, so they are made here (npm install runs `npm run generate`) instead of committed. The C++
 * capability shards and the docs stay tracked: the plugin builds from source with no Node step, and the docs are read
 * on GitHub.
 */
const UNTRACKED = [
  'src/tools/catalog/capabilities/generated/canonical-registry.generated.json',
  'src/tools/catalog/capabilities/generated/canonical-registry.generated.ts',
  'src/tools/catalog/capabilities/generated/parent-tool-definitions.generated.ts',
  'src/tools/catalog/capabilities/generated/capability-cost-index.generated.ts',
  'src/gateway/gateway-manifest.generated.json',
];
const untracked = ([path]: GeneratedTarget): boolean => UNTRACKED.some((suffix) => path.replace(/\\/g, '/').endsWith(suffix));

/**
 * Logs each missing or stale tracked target with the command that regenerates it; true when any drifted. Untracked
 * targets have nothing committed to drift from: they are written instead.
 */
export function reportDrift(targets: readonly GeneratedTarget[], label: string, fix: string): boolean {
  writeGeneratedFiles(targets.filter(untracked));
  const stale = targets.filter((target) => !untracked(target) && !upToDate(target));
  for (const [path] of stale) console.error(`[${label}] DRIFT: ${path} is missing or stale. Run ${fix}`);
  return stale.length > 0;
}
