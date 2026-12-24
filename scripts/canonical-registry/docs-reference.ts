// Generate the built-in action reference from the same records as the native registry.
import type { CapabilityRecord } from '../../src/tools/catalog/capabilities/model.js';
import { sortById as byId } from '../../src/utils/serialization/ordering.js';

export interface DocsReferenceInput {
  readonly records: readonly CapabilityRecord[];
  readonly catalogRevision: string;
}

const cell = (value: string): string =>
  value.replace(/\|/g, '&#124;').replace(/\r?\n/g, ' ').trim();

// The native record index advertises the first pair. Internal dispatchAction can name a different action or a whole tool.
function publicColumns(record: CapabilityRecord): string {
  const { tool, action } = record.legacyIds[0];
  return `| \`${record.id}\` | \`${tool}\` | \`${action}\` | ${record.behavior.effect} |`;
}

function requirement(base: string, raisedBy: Readonly<Record<string, string>> = {}): string {
  return [base, ...Object.keys(raisedBy).sort().map((name) => `\`${name}\`: ${raisedBy[name]}`)].join('; ');
}

const consent = (r: CapabilityRecord): string => requirement(r.policy.consent, r.policy.consentRaisedBy);

function parentSummaryRows(records: readonly CapabilityRecord[]): readonly string[] {
  const parents = [...new Set(records.map((r) => r.routing.parentTool))].sort();
  return parents.map((parent) => {
    const owned = records.filter((r) => r.routing.parentTool === parent);
    const count = (effect: string): number =>
      owned.filter((r) => r.behavior.effect === effect).length;
    const domains = [...new Set(owned.map((r) => r.discovery.domain))].sort();
    return (
      `| \`${parent}\` | ${owned.length} | ${count('read')} | ${count('write')} | ` +
      `${count('destructive')} | ${cell(domains.join(', '))} |`
    );
  });
}

export function buildActionReferenceDoc(input: DocsReferenceInput): string {
  const records = byId(input.records);
  const consented = records.filter((r) => r.policy.consent !== 'none' || Object.keys(r.policy.consentRaisedBy ?? {}).length > 0);
  const conditional = consented.filter((r) => r.policy.consent === 'none').length;
  const parents = new Set(records.map((r) => r.routing.parentTool));
  const pairs = records.reduce((total, r) => total + r.legacyIds.length, 0);
  const lines: string[] = [
    '<!-- GENERATED FILE - DO NOT EDIT.',
    '     Regenerate with `npm run generate`; `npm run registry:check` gates drift.',
    '     Source of truth: src/tools/catalog/capabilities/records/** -->',
    '',
    '# Action reference',
    '',
    `Catalog revision: \`${input.catalogRevision}\``,
    '',
    `The built-in catalog has ${records.length} capabilities, ${parents.size} internal parent tools and ${pairs} declared tool/action pairs.`,
    'Local clients use `unreal` for `search`, `describe`, `execute` and `configure`.',
    'Remote access also lists `unreal_look` for discovery and actions classified as `read`. Some reads change the editor view.',
    'Check `describe` for availability in your editor. Trusted extension plugins can add capabilities not listed here.',
    '',
    '## Reading a row',
    '',
    '- **Capability** — pass the full ID as `capability`, or use the **Tool** and **Action** columns as `tool` and `action`. Do not call the parent as a separate MCP tool.',
    '- **Effect** — `read`, `write` or `destructive`. Scope and consent are separate checks.',
    '- **Scope** — the base scope, followed by any additional scopes required by individual parameters. `admin` covers all scopes; `write` does not include `read`.',
    '- **Consent** — the base mode followed by any parameter-specific requirements. For example, `none; overwrite: explicit` means `overwrite: true` requires explicit consent.',
    '- **Conditional requirements** — an omitted parameter, `false`, `null`, an empty list or an empty object does not raise scope or consent. See [consent grants](gateway-client-guide.md#consent-grants).',
    '- **Legacy pairs** — the primary pair and any folded names. A folded name can select a specific member of a family.',
    '',
    '## Per-parent totals',
    '',
    '| Parent tool | Capabilities | read | write | destructive | Domains |',
    '| --- | --- | --- | --- | --- | --- |',
    ...parentSummaryRows(records),
    '',
    '## Capabilities requiring consent',
    '',
    `${consented.length - conditional} capabilities require consent by default. Another ${conditional} require it only for specific parameters.`,
    '',
    '| Capability | Tool | Action | Effect | Consent |',
    '| --- | --- | --- | --- | --- |',
    ...consented.map((r) => `${publicColumns(r)} ${consent(r)} |`),
    '',
    '## Full action reference',
    '',
    '| Capability | Tool | Action | Effect | Scope | Consent | Legacy pairs |',
    '| --- | --- | --- | --- | --- | --- | --- |',
    ...records.map((r) => {
      const scope = requirement(r.policy.requiredScope, r.policy.raisedBy);
      const legacy = r.legacyIds.map((pair) => `\`${pair.tool}.${pair.action}\``).join(' ');
      return `${publicColumns(r)} ${scope} | ${consent(r)} | ${legacy} |`;
    }),
    '',
  ];
  return lines.join('\n');
}
