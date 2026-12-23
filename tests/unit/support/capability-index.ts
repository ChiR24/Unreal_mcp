// tests/unit/support/capability-index.ts
// Lookup structures over the generated canonical registry, for the unit tests. Building it fails on an alias or a
// tool+action pair two records claim (GATEWAY_INDEX_CONFLICT), as the native index must never see one.
//
// The registry is the sole contract source for gateway discovery: the parent
// manifest is a legacy dispatch view and its per-tool union schema is NOT a
// capability contract. Everything here is derived from the record fields
// themselves (`legacyIds`, `aliases`, `discovery`) rather than from the
// separately-namespaced migration/alias tables, so a canonical ID never has to
// be translated between two ID spaces.
//
// The index is built once on first use and only ever read afterwards.

import {
  CANONICAL_CAPABILITY_RECORDS,
  CATALOG_REVISION
} from '../../../src/tools/catalog/capabilities/generated/canonical-registry.generated.js';
import type { CapabilityRecord } from '../../../src/tools/catalog/capabilities/model.js';
import { compareAscii } from '../../../src/utils/serialization/ordering.js';

type CapabilityIndex = {
  readonly records: readonly CapabilityRecord[];
  readonly byId: ReadonlyMap<string, CapabilityRecord>;
  readonly byAlias: ReadonlyMap<string, CapabilityRecord>;
  readonly byLegacyPair: ReadonlyMap<string, CapabilityRecord>;
  readonly byParentTool: ReadonlyMap<string, readonly CapabilityRecord[]>;
  readonly domains: readonly string[];
};

function legacyPairKey(tool: string, action: string): string {
  return `${tool}::${action}`;
}

/** What two records claim, as "<label> '<key>' is claimed by <ids>"; empty when every selector has one owner. */
function conflictsOf(label: string, claims: ReadonlyArray<readonly [key: string, id: string]>): string[] {
  const owners = new Map<string, Set<string>>();
  for (const [key, id] of claims) owners.set(key, (owners.get(key) ?? new Set<string>()).add(id));
  return [...owners]
    .filter(([, ids]) => ids.size > 1)
    .sort(([left], [right]) => compareAscii(left, right))
    .map(([key, ids]) => `${label} '${key}' is claimed by ${[...ids].sort(compareAscii).join(', ')}`);
}

function buildCapabilityIndex(source: readonly CapabilityRecord[]): CapabilityIndex {
  const records = Object.freeze([...source].sort((left, right) => compareAscii(left.id, right.id)));

  // Fail closed rather than let the maps below pick a silent winner: an
  // ambiguous selector in the generated catalogue is a build defect, and a
  // gateway that resolves it arbitrarily runs the wrong action on replay.
  const conflicts = [
    ...conflictsOf('alias', records.flatMap((record) => record.aliases.map((alias) => [alias, record.id] as const))),
    ...conflictsOf('tool+action', records.flatMap((record) =>
      record.legacyIds.map((legacy) => [legacyPairKey(legacy.tool, legacy.action), record.id] as const)))
  ];
  if (conflicts.length > 0) {
    throw new Error(
      `GATEWAY_INDEX_CONFLICT: the canonical catalogue contains ambiguous selectors - ${conflicts.join('; ')}. `
      + 'Give each capability a distinct alias and legacy pair, then regenerate.'
    );
  }

  const byId = new Map<string, CapabilityRecord>();
  const byAlias = new Map<string, CapabilityRecord>();
  const byLegacyPair = new Map<string, CapabilityRecord>();
  const byParentTool = new Map<string, CapabilityRecord[]>();
  for (const record of records) {
    byId.set(record.id, record);
    for (const alias of record.aliases) byAlias.set(alias, record);
    for (const legacy of record.legacyIds) byLegacyPair.set(legacyPairKey(legacy.tool, legacy.action), record);
    const siblings = byParentTool.get(record.routing.parentTool);
    if (siblings === undefined) byParentTool.set(record.routing.parentTool, [record]);
    else siblings.push(record);
  }

  const domains = Object.freeze([...new Set<string>(records.map((record) => record.discovery.domain))].sort(compareAscii));
  return Object.freeze({ records, byId, byAlias, byLegacyPair, byParentTool, domains });
}

let index: CapabilityIndex | undefined;

export function capabilityIndex(): CapabilityIndex {
  index ??= buildCapabilityIndex(CANONICAL_CAPABILITY_RECORDS);
  return index;
}

export function catalogRevision(): string {
  return CATALOG_REVISION;
}

type CapabilityResolution =
  | { readonly kind: 'canonical'; readonly record: CapabilityRecord }
  | { readonly kind: 'alias'; readonly record: CapabilityRecord; readonly alias: string }
  | { readonly kind: 'legacy'; readonly record: CapabilityRecord; readonly tool: string; readonly action: string }
  | { readonly kind: 'unknown' };

export function resolveCapability(reference: string): CapabilityResolution {
  const { byId, byAlias } = capabilityIndex();
  const canonical = byId.get(reference);
  if (canonical !== undefined) return { kind: 'canonical', record: canonical };
  const aliased = byAlias.get(reference);
  if (aliased !== undefined) return { kind: 'alias', record: aliased, alias: reference };
  return { kind: 'unknown' };
}

export function resolveLegacyPair(tool: string, action: string): CapabilityResolution {
  const record = capabilityIndex().byLegacyPair.get(legacyPairKey(tool, action));
  return record === undefined ? { kind: 'unknown' } : { kind: 'legacy', record, tool, action };
}
