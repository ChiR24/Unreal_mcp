// src/tools/catalog/capabilities/records/shared/fold-build.ts
//
// Assembles the single folded record a fold spec produces from its resolved
// members: union schema, legacy pairs with pins, aliases, discovery text and
// behaviour/cost facets.

import type {
  CapabilityRecordSource,
  CapabilityVariantRequirement,
  Draft202012ObjectSchema,
  JsonObject,
  JsonValue,
  LegacyCapabilityId,
} from '../../model.js';
import {
  CapabilityAliasSchema,
  CapabilityIdSchema,
  LegacyActionNameSchema,
  LegacyToolNameSchema,
} from '../../identifiers.js';
import type { FoldSpec, MemberEntry } from './fold-types.js';
import { sameJson, unique } from './fold-support.js';
import { intersectRequired, mergeProperties } from './fold-widen.js';

const LATENCY_RANK: Readonly<Record<string, number>> = { instant: 0, interactive: 1, 'long-running': 2 };
const RESOURCE_RANK: Readonly<Record<string, number>> = { low: 0, medium: 1, high: 2 };

type Scope = CapabilityRecordSource['policy']['requiredScope'];
const SCOPE_RANK: Readonly<Record<Scope, number>> = { read: 0, write: 1, destructive: 2, admin: 3 };

const namespaceOf = (id: string): string => id.slice(0, id.lastIndexOf('.'));

type Consent = CapabilityRecordSource['policy']['consent'];
const CONSENT_RANK: Readonly<Record<Consent, number>> = { none: 0, explicit: 1, elevated: 2 };

// The strictest value per parameter across the members' maps.
function strictest<T extends string>(maps: readonly (Readonly<Record<string, T>> | undefined)[], ranks: Readonly<Record<T, number>>): Record<string, T> {
  const out: Record<string, T> = {};
  for (const [name, value] of maps.flatMap((map) => Object.entries(map ?? {}) as [string, T][])) {
    const held = out[name];
    if (held === undefined || ranks[value] > ranks[held]) out[name] = value;
  }
  return out;
}

// Members share scope, consent and data access (assertFoldable). A parameter one member raises the scope or the
// consent for raises it for the family too, since that member is the one declaring it; the strictest wins if two raise
// the same one.
function foldPolicy(first: CapabilityRecordSource, members: readonly CapabilityRecordSource[]): CapabilityRecordSource['policy'] {
  const raisedBy = strictest(members.map((member) => member.policy.raisedBy), SCOPE_RANK);
  const consentRaisedBy = strictest(members.map((member) => member.policy.consentRaisedBy), CONSENT_RANK);
  return {
    ...first.policy,
    ...(Object.keys(raisedBy).length > 0 ? { raisedBy } : {}),
    ...(Object.keys(consentRaisedBy).length > 0 ? { consentRaisedBy } : {})
  };
}
const actionProp = (): JsonObject => ({ type: 'string', description: 'The action to execute on the parent tool.' });

// Union of every member's group: each member's own group is a subset, so the
// union accepts what every member accepted and still refuses a bare call no
// member would have accepted. A member with no group accepts a parameterless
// call, so the obligation drops rather than imposing a sibling's group on it.
function unionRequiredOneOf(members: readonly CapabilityRecordSource[]): readonly string[] | undefined {
  if (members.length === 0) return undefined;
  if (!members.every((member) => member.schemas.input.requiredOneOf !== undefined)) return undefined;
  const union = unique(members.flatMap((member) => [...(member.schemas.input.requiredOneOf ?? [])]));
  return union.length === 0 ? undefined : union;
}

// Which variants declare each parameter the variants do not all share. A call
// that omits the selector but sends `operations` can only mean the batch
// variant; without this it ran the default variant, which ignored the steps.
function declaredBy(
  entries: readonly MemberEntry[],
  members: readonly CapabilityRecordSource[],
  side: 'input' | 'output' = 'input',
): Record<string, string[]> | undefined {
  const owners: Record<string, string[]> = {};
  let variants = 0;
  entries.forEach((entry, index) => {
    const properties = members[index]?.schemas[side].properties;
    if (entry.value === undefined || properties === undefined) return;
    variants += 1;
    for (const name of Object.keys(properties)) {
      if (name !== 'action') (owners[name] ??= []).push(entry.value);
    }
  });
  // A variant answers with what its own example shows: an output its record never declared (a sibling's record does)
  // is its own too, or a describe of that variant hid a field its reply carries (sequence stop's currentFrame).
  if (side === 'output') {
    entries.forEach((entry, index) => {
      const member = members[index];
      if (entry.value === undefined || member === undefined || member.schemas.output.properties === undefined) return;
      for (const example of member.examples) {
        for (const name of Object.keys(example.output)) {
          const listed = owners[name];
          if (listed !== undefined && !listed.includes(entry.value)) listed.push(entry.value);
        }
      }
    });
  }
  const distinct = Object.entries(owners).filter(([, values]) => values.length < variants);
  return distinct.length === 0 ? undefined : Object.fromEntries(distinct);
}

// Each variant's own words for a parameter it shares with others by name, where they differ from the description the
// union schema keeps (the first variant's): `amount` is bloom intensity for one variant and a share of the screen for
// another, and a describe of the second read the first's. 321 parameters of 83 families differed.
const descriptionOf = (definition: JsonValue | undefined): string | undefined => {
  const text = typeof definition === 'object' && definition !== null ? (definition as { description?: unknown }).description : undefined;
  return typeof text === 'string' ? text : undefined;
};

function describedBy(
  entries: readonly MemberEntry[],
  members: readonly CapabilityRecordSource[],
  folded: JsonObject,
  selector: string,
): Record<string, Record<string, string>> | undefined {
  const out: Record<string, Record<string, string>> = {};
  entries.forEach((entry, index) => {
    const properties = members[index]?.schemas.input.properties;
    if (entry.value === undefined || properties === undefined) return;
    for (const [name, definition] of Object.entries(properties)) {
      const own = descriptionOf(definition);
      const shared = descriptionOf(folded[name]);
      if (name === 'action' || name === selector || own === undefined || own === shared) continue;
      (out[name] ??= {})[entry.value] = own;
    }
  });
  return Object.keys(out).length === 0 ? undefined : out;
}

// What each member action's own record requires beyond the union schema, which
// keeps only what every member requires: 592 variants lost a requirement, so a
// draw without location passed the gateway and failed in the engine.
function requires(
  entries: readonly MemberEntry[],
  members: readonly CapabilityRecordSource[],
  folded: Draft202012ObjectSchema,
): Record<string, CapabilityVariantRequirement> | undefined {
  const out: Record<string, CapabilityVariantRequirement> = {};
  entries.forEach((entry, index) => {
    const input = members[index]?.schemas.input;
    if (input === undefined) return;
    const required = input.required.filter((name) => name !== 'action' && !folded.required.includes(name));
    const oneOf = input.requiredOneOf !== undefined && !sameJson(input.requiredOneOf, folded.requiredOneOf)
      ? input.requiredOneOf
      : undefined;
    if (required.length > 0 || oneOf !== undefined) {
      out[entry.action] = { ...(required.length > 0 ? { required } : {}), ...(oneOf === undefined ? {} : { oneOf: [...oneOf] }) };
    }
  });
  return Object.keys(out).length === 0 ? undefined : out;
}

function objectSchema(
  template: Draft202012ObjectSchema,
  properties: JsonObject,
  required: readonly string[],
  requiredOneOf?: readonly string[],
): Draft202012ObjectSchema {
  return {
    $schema: template.$schema,
    type: 'object',
    properties,
    required: [...required],
    additionalProperties: false,
    ...(requiredOneOf === undefined ? {} : { requiredOneOf: [...requiredOneOf] }),
  };
}

function maxBy<T extends string>(values: readonly T[], rank: Readonly<Record<string, number>>): T {
  return values.reduce((best, value) => ((rank[value] ?? 0) > (rank[best] ?? 0) ? value : best));
}

/** The members' read-back check, kept on the folded record: one every member shares, else the fold is refused (a
 *  folded record dropped it, and its receipts then went unverified). */
function foldReadBack(members: readonly CapabilityRecordSource[]): { readBack?: CapabilityRecordSource['behavior']['readBack'] } {
  const declared = members.map((member) => member.behavior.readBack);
  if (declared.every((readBack) => readBack === undefined)) return {};
  const first = JSON.stringify(declared[0]);
  if (declared.some((readBack) => JSON.stringify(readBack) !== first)) {
    throw new Error(`folded members declare different readBack checks: ${members.map((member) => member.id).join(', ')}`);
  }
  return { readBack: declared[0] };
}

export function buildFolded(
  parentTool: string,
  spec: FoldSpec,
  entries: readonly MemberEntry[],
  members: readonly CapabilityRecordSource[],
): CapabilityRecordSource {
  const tool = LegacyToolNameSchema.parse(parentTool);
  const first = members[0];
  if (first === undefined) throw new Error(`fold ${spec.primary}: no members`);
  const context = `fold ${spec.primary} (${parentTool})`;
  const namespace = namespaceOf(String(first.id));
  const primaryIndex = entries.findIndex((entry) => entry.action === spec.primary);
  const base = members[primaryIndex] ?? first;
  const selector = spec.selector;
  const selected = entries.filter((entry): entry is MemberEntry & { value: string } => entry.value !== undefined);
  if (spec.selectorDefault !== undefined && !selected.some((entry) => entry.value === spec.selectorDefault)) {
    throw new Error(`fold ${spec.primary}: selectorDefault '${spec.selectorDefault}' is not one of its selector values`);
  }
  // The value an omitted selector takes: the primary's own, else the one the spec names (the gateway applies it).
  const primaryValue = entries[primaryIndex]?.value ?? spec.selectorDefault;
  // An old name kept with no pin is taken for the twin of the variant an omitted selector runs: its lines and examples
  // are shown as that variant's. One that dispatches as another variant does (save_level_as, the twin of save_as)
  // must carry that variant's value, which aliasMembers' map form gives it.
  entries.forEach((entry, index) => {
    if (selector === undefined || entry.value !== undefined || entry.pin !== undefined) return;
    const twin = selected.find((other) => members[entries.indexOf(other)]?.routing.dispatchAction === members[index]?.routing.dispatchAction);
    if (twin !== undefined && twin.value !== primaryValue) {
      throw new Error(`fold ${spec.primary}: old name '${entry.action}' dispatches as '${twin.action}' does: list it under aliasMembers as { ${twin.value}: '${entry.action}' }`);
    }
  });
  const memberActions = new Set(entries.map((entry) => entry.action));

  const inputProperties: Record<string, JsonValue> = {
    ...(Object.hasOwn(base.schemas.input.properties, 'action') ? { action: actionProp() } : {}),
    ...mergeProperties(members, 'input', context),
  };
  if (selector !== undefined) {
    const label = spec.primary.replace(/_/g, ' ');
    // Each variant's own summary, under the selector describe shows: once folded, the members' summaries reached no
    // caller, so what a variant does, its defaults and refusals included, went unsaid. A sibling's action name in
    // one becomes the selector value a caller sends: only an underscored name, which is never prose. A one-word one
    // is also a word ("the toolbar pause", "the undo history" read "control=pause", "history=undo"), and its old
    // name stays callable.
    const asSelector = (text: string): string => selected.filter((entry) => entry.action.includes('_')).reduce((line, entry) =>
      line.replace(new RegExp(`(^|[^A-Za-z0-9_])${entry.action}(?=[^A-Za-z0-9_]|$)`, 'g'), `$1${selector}=${entry.value}`), text);
    const variantGuide = selected.flatMap((entry) => {
      const summary = members[entries.indexOf(entry)]?.discovery.summary;
      return summary === undefined || summary === spec.summary ? [] : [`\n${entry.value}: ${asSelector(summary)}`];
    });
    inputProperties[selector] = {
      type: 'string',
      enum: selected.map((entry) => entry.value),
      description: (primaryValue === undefined
        ? `Which ${label} variant to run.`
        : `Which ${label} variant to run; omit for '${primaryValue}'.`) + variantGuide.join(''),
      ...(primaryValue === undefined ? {} : { default: primaryValue }),
    };
  }
  const selectorRequired = selector !== undefined && primaryValue === undefined;
  // Whether `action` is listed as required follows the base record: the
  // gateway always supplies it, so the listing is contract style, not a gate.
  const inputRequired = unique([
    ...(base.schemas.input.required.includes('action') ? ['action'] : []),
    ...(selectorRequired ? [selector] : []),
    ...intersectRequired(members, 'input'),
  ]);
  const input = objectSchema(first.schemas.input, inputProperties, inputRequired, unionRequiredOneOf(members));
  const outputProperties = mergeProperties(members, 'output', context);
  const output = objectSchema(first.schemas.output, outputProperties, unique(['success', ...intersectRequired(members, 'output')]));

  const id = CapabilityIdSchema.parse(`${namespace}.${spec.primary}`);
  const legacyIds: LegacyCapabilityId[] = [];
  const primaryPair = members[primaryIndex]?.legacyIds[0];
  legacyIds.push(primaryPair !== undefined
    ? primaryPair
    : { tool, action: LegacyActionNameSchema.parse(spec.primary) });
  entries.forEach((entry, index) => {
    if (index === primaryIndex) return;
    // A member's own aliases go on its pair, so a call by one runs that variant as its old name does: gathered on
    // the record alone, blueprint.add_component_to_blueprint (add_scs_component's) named no variant and edit_scs
    // refused it for the missing selector. A name standing in with another member's record declared none of them.
    const member = members[index];
    const own = member !== undefined && String(member.legacyIds[0]?.action) === entry.action
      ? member.aliases.filter((alias) => String(alias) !== String(id))
      : [];
    legacyIds.push({
      tool,
      action: LegacyActionNameSchema.parse(entry.action),
      folded: selector === undefined || entry.pin === undefined ? {} : { [selector]: entry.pin },
      ...(own.length === 0 ? {} : { aliases: own }),
    });
  });

  const aliases = unique(
    members.flatMap((member, index) => [
      ...(index === primaryIndex ? [] : [`${namespace}.${entries[index]?.action ?? ''}`]),
      ...member.aliases.map(String),
    ]),
  ).filter((alias) => alias !== String(id)).map((alias) => CapabilityAliasSchema.parse(alias));

  const derivedTopics = unique(members.flatMap((member) =>
    member.discovery.topics.filter((topic) => !memberActions.has(topic) && topic !== spec.primary)));
  // A spec's topics add to its members' own: replacing them took 229 authored phrasings
  // ("press play", "actor position", "create actor") out of search.
  const topics = unique([spec.primary, ...(spec.topics ?? []), ...derivedTopics]);
  // A member's line holds for its own variant: "PIE is already running" is why play refuses, not
  // stop. A line every variant carries stays bare; the rest name the variants they are about. An old name kept with
  // no pin (aliasMembers) is checked as the variant an omitted selector runs and is that variant's twin (the check
  // above), so its lines are that variant's: left bare, "use the destroy_actor verb" showed under delete_by_tag's
  // own describe.
  const variantLines = (pick: (member: CapabilityRecordSource) => readonly string[]): string[] => {
    const owners = new Map<string, Set<string>>();
    members.forEach((member, index) => {
      const value = entries[index]?.value ?? entries[index]?.pin ?? primaryValue;
      for (const line of pick(member)) {
        const values = owners.get(line) ?? new Set<string>();
        if (value !== undefined) values.add(value);
        owners.set(line, values);
      }
    });
    return [...owners].map(([line, values]) => selector === undefined || values.size === 0 || values.size >= selected.length
      ? line
      : `${selector}=${[...values].join('|')}: ${line}`);
  };
  // Every variant's lines, labelled: a cap of 6 cut struct.edit_struct's 13 variants to their first 6.
  const whenToUse = spec.whenToUse ?? variantLines((member) => member.discovery.whenToUse);
  // A member's "(use create_node)" names a variant of this very record once folded; carried over,
  // it sent callers away from the capability they had already found.
  const ownActions = [spec.primary, ...memberActions];
  const pointsInside = (line: string): boolean =>
    ownActions.some((action) => new RegExp(`(^|[^A-Za-z0-9_])${action}([^A-Za-z0-9_]|$)`).test(line));
  const whenNotToUse = spec.whenNotToUse
    ?? variantLines((member) => member.discovery.whenNotToUse.filter((line) => !pointsInside(line)));

  const idempotency = members.every((member) => member.behavior.idempotency === first.behavior.idempotency)
    ? first.behavior.idempotency
    : 'non-idempotent';

  // A family's most capable variant teaches the most: edit_graph showed one add_node, never a batch.
  const exampleIndex = spec.exampleFrom === undefined ? -1 : entries.findIndex((entry) => entry.action === spec.exampleFrom);
  if (spec.exampleFrom !== undefined && exampleIndex < 0) throw new Error(`${context}: exampleFrom '${spec.exampleFrom}' is not a member`);
  const example = (members[exampleIndex] ?? base).examples[0];
  // The example is the base member's, so it carries that member's own value, never selectorDefault.
  const exampleValue = exampleIndex >= 0 ? entries[exampleIndex]?.value : entries[primaryIndex]?.value ?? selected[0]?.value;
  const exampleInput: JsonObject = {
    ...(example?.input ?? {}),
    action: spec.primary,
    ...(selector !== undefined && exampleValue !== undefined ? { [selector]: exampleValue } : {}),
  };

  // Each variant's own example, as a call of this record: the record's examples hold one variant's, and a describe
  // of one variant shows that variant's. Only the example of a member's own record (one standing in for another
  // name has none of its own), and never one written for another action.
  const variantExamples: Record<string, JsonObject> = {};
  if (selector !== undefined) {
    for (const entry of selected) {
      const member = members[entries.indexOf(entry)];
      const own = member?.examples[0]?.input;
      const isOwnRecord = String(member?.legacyIds[0]?.action) === entry.action;
      if (own === undefined || !isOwnRecord || (own.action !== undefined && own.action !== entry.action)) continue;
      variantExamples[entry.value] = {
        ...Object.fromEntries(Object.entries(own).filter(([key]) => key !== 'action' && key !== 'subAction' && key !== selector)),
        [selector]: entry.value,
      };
    }
  }
  const owners = selector === undefined ? undefined : declaredBy(entries, members);
  // The same for what each variant answers with: a describe of one variant lists its own outputs.
  const outputOwners = selector === undefined ? undefined : declaredBy(entries, members, 'output');
  const variantRequires = selector === undefined ? undefined : requires(entries, members, input);
  const variantWords = selector === undefined ? undefined : describedBy(entries, members, inputProperties, selector);

  return {
    id,
    aliases,
    legacyIds,
    discovery: {
      domain: first.discovery.domain,
      family: first.discovery.family,
      topics,
      summary: spec.summary,
      whenToUse,
      whenNotToUse,
    },
    schemas: { input, output },
    examples: [{ title: spec.summary, input: exampleInput, output: example?.output ?? { success: true } }],
    availability: first.availability,
    behavior: {
      effect: first.behavior.effect,
      idempotency,
      longRunning: members.some((member) => member.behavior.longRunning),
      safeToRetry: members.every((member) => member.behavior.safeToRetry),
      ...foldReadBack(members),
    },
    policy: foldPolicy(first, members),
    cost: {
      latency: maxBy(members.map((member) => member.cost.latency), LATENCY_RANK) as CapabilityRecordSource['cost']['latency'],
      resources: maxBy(members.map((member) => member.cost.resources), RESOURCE_RANK) as CapabilityRecordSource['cost']['resources'],
    },
    routing: {
      parentTool: tool,
      dispatchAction: base.routing.dispatchAction,
      ...(selector === undefined
        ? {}
        : {
          dispatchBy: {
            param: selector,
            actions: Object.fromEntries(selected.map((entry) => [entry.value, LegacyActionNameSchema.parse(entry.action)])),
            ...(owners === undefined ? {} : { declaredBy: owners }),
            ...(outputOwners === undefined ? {} : { outputsBy: outputOwners }),
            ...(variantRequires === undefined ? {} : { requires: variantRequires }),
            ...(Object.keys(variantExamples).length === 0 ? {} : { examples: variantExamples }),
            ...(variantWords === undefined ? {} : { describedBy: variantWords }),
          },
        }),
    },
  };
}
