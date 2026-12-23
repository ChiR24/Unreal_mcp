// Shared source-contract test helpers for the plugin contract suites.
//
// These were duplicated verbatim across the `tests/unit/plugin/*contracts.test.ts`
// suites; both countPureLines (10 copies) and sliceBetween (3 copies) asserted
// the same 250-line ceiling and the same brace-slicing behavior, so a drift in
// one suite's copy could silently weaken the contract gate for that file. A
// single implementation keeps the gate identical everywhere it runs.

import { readdirSync } from 'node:fs';

/** Pure (non-blank, non-comment) line count, mirroring the CI source-contract ceiling. */
export function countPureLines(source: string): number {
  return source
    .split(/\r?\n/u)
    .filter((line) => !/^\s*$/u.test(line) && !/^\s*(?:#|\/\/)/u.test(line))
    .length;
}

/**
 * Whether a plugin source, named from plugins/ or from a module's Private/, is automation tests or what they share: a
 * *Tests.cpp beside the code it tests, or anything in a folder named Tests. Domains/Play/Tests is the play-test feature
 * instead, held to the contracts like any other.
 */
export function isTestSource(file: string): boolean {
  const path = file.replaceAll('\\', '/');
  return path.endsWith('Tests.cpp') || (/(?:^|\/)Tests\//u.test(path) && !/(?:^|\/)Domains\/Play\/Tests\//u.test(path));
}

/** Every handwritten .cpp and .h of the plugins, tests included, named from plugins/ with forward slashes. */
export function pluginSources(): string[] {
  return readdirSync('plugins', { recursive: true, encoding: 'utf8' })
    .map((file) => file.replaceAll('\\', '/'))
    .filter((file) => /\.(?:cpp|h)$/u.test(file) && !/\/(?:Intermediate|Binaries|ThirdParty|Generated)\//u.test(file));
}

/** The plugin sources a contract holds to its rule: all but the tests. */
export const productSources = (): string[] => pluginSources().filter((file) => !isTestSource(file));

/** Slices between the first occurrence of `start` and the `end` that follows it, a Windows checkout's line ends read as \n. */
export function sliceBetween(text: string, start: string, end: string): string {
  const source = text.replaceAll('\r\n', '\n');
  const from = source.indexOf(start);
  if (from === -1) {
    return '';
  }
  const to = source.indexOf(end, from + start.length);
  return source.slice(from, to === -1 ? undefined : to);
}
