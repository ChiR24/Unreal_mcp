// Unit tests for the fold transform itself: widen()'s schema algebra and
// applyFolds()'s position math / throw paths. fold.ts runs at module load for
// every parent, so a bad merge changes the shipped contract for every callable
// pair — these pin the merge rules directly, independent of any one fold.
import { describe, expect, it } from 'vitest';
import type { CapabilityRecordSource, JsonObject } from '../../../src/tools/catalog/capabilities/model.js';
import { CapabilityAliasSchema } from '../../../src/tools/catalog/capabilities/identifiers.js';
import { createCapabilityRecord } from '../../../src/tools/catalog/capabilities/parser.js';
import { buildCoreRecord } from '../../../src/tools/catalog/capabilities/records/core/builder.js';
import { applyFolds, byName, type FoldSpec } from '../../../src/tools/catalog/capabilities/records/shared/fold.js';
import { ALL_CAPABILITY_RECORDS } from '../../../src/tools/catalog/capabilities/records/aggregate.js';
import { ALL_UNFOLDED_CAPABILITY_SOURCES } from '../../../src/tools/catalog/capabilities/records/unfolded.js';

const member = (
  action: string,
  inputProps: JsonObject,
  required: readonly string[],
  requiredOneOf?: readonly string[],
  whenNotToUse: readonly string[] = [],
): CapabilityRecordSource =>
  buildCoreRecord({
    parentTool: 'system_control',
    action,
    domain: 'test-domain',
    family: 'test-family',
    summary: action,
    whenToUse: [],
    whenNotToUse,
    inputProps,
    required,
    requiredOneOf,
    effect: 'read',
    costLatency: 'instant',
    costResources: 'low',
    exampleInput: {},
    exampleOutput: { success: true },
  });

const FOLD: FoldSpec = {
  primary: 'query', selector: 'which', summary: 'query variants',
  members: { one: 'q_one', two: 'q_two' },
};

const foldTwo = (
  inputOne: JsonObject,
  inputTwo: JsonObject,
  required: readonly string[],
  spec: FoldSpec = FOLD,
): CapabilityRecordSource =>
  applyFolds(
    [member('q_one', inputOne, required), member('q_two', inputTwo, required)],
    [spec],
    'system_control',
  )[0] as CapabilityRecordSource;

describe('widen() merge rules (two-member folds)', () => {
  it('unions enums of a shared property', () => {
    const merged = foldTwo(
      { kind: { type: 'string', enum: ['x'] } },
      { kind: { type: 'string', enum: ['y'] } },
      ['kind'],
    );
    expect((merged.schemas.input.properties.kind as JsonObject).enum).toEqual(['x', 'y']);
  });

  it('drops a shared default the members disagree on', () => {
    const merged = foldTwo(
      { depth: { type: 'number', default: 1 } },
      { depth: { type: 'number', default: 2 } },
      ['depth'],
    );
    expect(merged.schemas.input.properties.depth).toEqual({ type: 'number' });
  });

  it('drops a one-sided default instead of imposing it on the sibling member calls', () => {
    const merged = foldTwo(
      { depth: { type: 'number', default: 7 } },
      { depth: { type: 'number' } },
      ['depth'],
    );
    expect(merged.schemas.input.properties.depth).toEqual({ type: 'number' });
  });

  it('widens numeric bounds to the looser side', () => {
    const merged = foldTwo(
      { depth: { type: 'number', minimum: 0, maximum: 10 } },
      { depth: { type: 'number', minimum: 5, maximum: 100 } },
      ['depth'],
    );
    expect(merged.schemas.input.properties.depth).toEqual({ type: 'number', minimum: 0, maximum: 100 });
  });

  // Execute holds an input string with no maxLength to DEFAULT_STRING_MAX_LENGTH (the name limit), so on the input side
  // a missing maxLength is that default, not unbounded.
  it('keeps a string cap one member raised past the default', () => {
    const merged = foldTwo(
      { code: { type: 'string', maxLength: 65536 } },
      { code: { type: 'string' } },
      ['code'],
    );
    expect(merged.schemas.input.properties.code).toEqual({ type: 'string', maxLength: 65536 });
  });

  it('keeps a raised string cap when the other member leaves the value untyped', () => {
    const merged = foldTwo(
      { value: { type: 'string', maxLength: 65536 } },
      { value: {} },
      ['value'],
    );
    expect(merged.schemas.input.properties.value).toEqual({ maxLength: 65536 });
  });

  it('drops a one-sided string cap under the default, which is the wider', () => {
    const merged = foldTwo(
      { tag: { type: 'string', maxLength: 40 } },
      { tag: { type: 'string' } },
      ['tag'],
    );
    expect(merged.schemas.input.properties.tag).toEqual({ type: 'string' });
  });

  it('drops a narrowing keyword declared by one member only', () => {
    const merged = foldTwo(
      { tag: { type: 'string', pattern: '^a' } },
      { tag: { type: 'string' } },
      ['tag'],
    );
    expect(merged.schemas.input.properties.tag).toEqual({ type: 'string' });
  });

  it('drops a one-sided type instead of narrowing the free member', () => {
    const merged = foldTwo(
      { value: { type: 'number' } },
      { value: {} },
      ['value'],
    );
    expect(merged.schemas.input.properties.value).toEqual({});
  });

  it('refuses an input-side type disagreement', () => {
    expect(() => foldTwo(
      { value: { type: 'number' } },
      { value: { type: 'string' } },
      ['value'],
    )).toThrow(/is typed .* by different members/);
  });

  it('drops nested properties declared by one member only', () => {
    const merged = foldTwo(
      {
        loc: {
          type: 'object',
          properties: { x: { type: 'number' }, y: { type: 'number' } },
          required: ['x'],
        },
      },
      {
        loc: {
          type: 'object',
          properties: { x: { type: 'number' } },
          required: ['x'],
        },
      },
      ['loc'],
    );
    const loc = merged.schemas.input.properties.loc as JsonObject;
    expect(Object.keys(loc.properties as JsonObject)).toEqual(['x']);
  });

  it('drops nested required declared by one member only', () => {
    const merged = foldTwo(
      { loc: { type: 'object', properties: { x: { type: 'number' } }, required: ['x'] } },
      { loc: { type: 'object', properties: { x: { type: 'number' } } } },
      ['loc'],
    );
    const loc = merged.schemas.input.properties.loc as JsonObject;
    expect(loc.required).toBeUndefined();
  });

  it('drops a shared closed interior once the members declare different nested keys', () => {
    const merged = foldTwo(
      { loc: { type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' } }, additionalProperties: false } },
      { loc: { type: 'object', properties: { x: { type: 'number' } }, additionalProperties: false } },
      ['loc'],
    );
    const loc = merged.schemas.input.properties.loc as JsonObject;
    expect(Object.keys(loc.properties as JsonObject)).toEqual(['x']);
    expect(loc.additionalProperties).toBeUndefined();
  });

  it('keeps a shared closed interior while the members declare the same nested keys', () => {
    const merged = foldTwo(
      { loc: { type: 'object', description: 'L', properties: { x: { type: 'number' } }, additionalProperties: false } },
      { loc: { type: 'object', properties: { x: { type: 'number' } }, additionalProperties: false } },
      ['loc'],
    );
    const loc = merged.schemas.input.properties.loc as JsonObject;
    expect(loc.additionalProperties).toBe(false);
  });

  it('unions every member requiredOneOf group into the folded obligation', () => {
    const folded = applyFolds(
      [
        member('q_one', { a: { type: 'string' }, b: { type: 'string' } }, [], ['a', 'b']),
        member('q_two', { c: { type: 'string' } }, [], ['c']),
      ],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(folded.schemas.input.requiredOneOf).toEqual(['a', 'b', 'c']);
  });

  it('drops the obligation when any member accepts a parameterless call', () => {
    const folded = applyFolds(
      [member('q_one', { a: { type: 'string' } }, [], ['a']), member('q_two', {}, [])],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(folded.schemas.input.requiredOneOf).toBeUndefined();
  });
});

describe('folded variant summaries', () => {
  const described = (action: string, summary: string): CapabilityRecordSource => ({
    ...member(action, {}, []),
    discovery: { ...member(action, {}, []).discovery, summary },
  });

  it('lists every variant summary under the selector, naming siblings by selector value', () => {
    const folded = applyFolds(
      [described('q_one', 'Reads one thing; for two use q_two.'), described('q_two', 'Reads two things.')],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    const selector = folded.schemas.input.properties.which as JsonObject;
    expect(selector.description).toBe('Which query variant to run.\none: Reads one thing; for two use which=two.\ntwo: Reads two things.');
  });

  it('reaches the shipped records: a folded family lists what each variant does', () => {
    const family = ALL_CAPABILITY_RECORDS.find((record) => String(record.id) === 'system_control.configure_performance');
    const selector = family?.schemas.input.properties.setting as JsonObject | undefined;
    expect(selector?.description).toContain('\nframe_rate_limit: Cap the frame rate of this editor session');
    expect(selector?.description).toContain('(setting=vsync, setting=frame_rate_limit)');
  });

  it('leaves out a variant whose summary is the family summary', () => {
    const folded = applyFolds(
      [described('q_one', 'query variants'), described('q_two', 'Reads two things.')],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect((folded.schemas.input.properties.which as JsonObject).description).toBe('Which query variant to run.\ntwo: Reads two things.');
  });
});

describe('folded variant examples', () => {
  it('carries each variant\'s own example as a call of the family', () => {
    const family = ALL_CAPABILITY_RECORDS.find((record) => String(record.id) === 'manage_gas.configure_gameplay_effect');
    const dispatchBy = family?.routing.dispatchBy;
    expect(dispatchBy?.examples?.stacking).toEqual({
      effectPath: '/Game/GE_Damage', stackingType: 'AggregateByTarget', stackLimitCount: 3, setting: 'stacking',
    });
    expect(Object.keys(dispatchBy?.examples ?? {})).toEqual(Object.keys(dispatchBy?.actions ?? {}));
  });

  it('says which variants answer with an output they do not all share', () => {
    const family = ALL_CAPABILITY_RECORDS.find((record) => String(record.id) === 'manage_gas.configure_gameplay_effect');
    expect(family?.routing.dispatchBy?.outputsBy?.note).toEqual(['duration', 'stacking']);
    expect(family?.routing.dispatchBy?.outputsBy?.success).toBeUndefined();
  });

  it('leaves out an example written for another action', () => {
    const stray: CapabilityRecordSource = {
      ...member('q_two', {}, []),
      examples: [{ title: 'another action', input: { action: 'q_other' }, output: { success: true } }],
    };
    const folded = applyFolds([member('q_one', {}, []), stray], [FOLD], 'system_control')[0] as CapabilityRecordSource;
    expect(folded.routing.dispatchBy?.examples).toEqual({ one: { which: 'one' } });
  });
});

describe('applyFolds position math and throw paths', () => {
  const records = (): readonly CapabilityRecordSource[] =>
    ['a_one', 'a_two', 'keep', 'b_one', 'b_two']
      .map((action) => member(action, {}, []));

  const FOLD_A: FoldSpec = { primary: 'fused_a', selector: 'kind', summary: 's', members: { one: 'a_one', two: 'a_two' } };
  const FOLD_B: FoldSpec = { primary: 'fused_b', selector: 'kind', summary: 's', members: { one: 'b_one', two: 'b_two' } };

  it('replaces members at the first member position, preserving other order', () => {
    const folded = applyFolds(records(), [FOLD_A, FOLD_B], 'system_control');
    expect(folded.map((record) => String(record.legacyIds[0]?.action))).toEqual(['fused_a', 'keep', 'fused_b']);
  });

  it('refuses a fold naming a member that does not exist', () => {
    expect(() => applyFolds(records(), [{ primary: 'x', summary: 's', members: ['a_one', 'missing'] }], 'system_control'))
      .toThrow(/not found/);
  });

  it('refuses a fold whose new primary collides with an unrelated record', () => {
    expect(() => applyFolds(
      records(),
      [{ primary: 'keep', selector: 'kind', summary: 's', members: { one: 'a_one', two: 'a_two' } }],
      'system_control',
    )).toThrow(/an unrelated record already uses that action/);
  });

  it('refuses a duplicate member action', () => {
    expect(() => applyFolds(records(), [{ primary: 'x', summary: 's', members: ['a_one', 'a_one'] }], 'system_control'))
      .toThrow(/listed twice/);
  });

  it('refuses folding an already-folded record', () => {
    const once = applyFolds(records(), [FOLD_A], 'system_control');
    // 'fused_a' now declares routing.dispatchBy, so the is-itself-a-fold guard fires.
    expect(() => applyFolds(
      once,
      [{ primary: 'fused_b', selector: 'kind', summary: 's', members: { one: 'fused_a', two: 'keep' } }],
      'system_control',
    )).toThrow(/is itself a fold/);
  });

  it('keeps the primary member as the advertised pair when it is one of the members', () => {
    const folded = applyFolds(
      records(),
      [{ primary: 'a_one', selector: 'kind', summary: 's', members: { one: 'a_one', two: 'a_two' } }],
      'system_control',
    );
    const record = folded[0] as CapabilityRecordSource;
    expect(String(record.legacyIds[0]?.action)).toBe('a_one');
    expect(record.legacyIds[1]?.folded).toEqual({ kind: 'two' });
    expect((record.schemas.input.properties.kind as JsonObject).default).toBe('one');
    expect(record.schemas.input.required).not.toContain('kind');
  });

  it('requires the selector when the primary is a new name', () => {
    const record = foldTwo({}, {}, []);
    expect(record.schemas.input.required).toContain('which');
    expect((record.schemas.input.properties.which as JsonObject).default).toBeUndefined();
  });

  it('refuses a string-list alias member under a required selector (its old name could not validate)', () => {
    expect(() => foldTwo({}, {}, [], { ...FOLD, aliasMembers: ['legacy_extra'] })).toThrow();
  });

  it('pins a map-form alias member to the selector value its name implied', () => {
    const source = member('legacy_extra', {}, []);
    const members = [member('q_one', {}, []), member('q_two', {}, []), source];
    const folded = applyFolds(
      members,
      [{ ...FOLD, aliasMembers: { one: 'legacy_extra' } }],
      'system_control',
    );
    const record = folded[0] as CapabilityRecordSource;
    const aliasPair = record.legacyIds.find((legacy) => String(legacy.action) === 'legacy_extra');
    expect(aliasPair?.folded).toEqual({ which: 'one' });
    expect(() => createCapabilityRecord(record)).not.toThrow();
  });

  it('reads a plain alias member as the default variant\'s twin, and refuses one that dispatches as another variant', () => {
    const says = (record: CapabilityRecordSource, line: string): CapabilityRecordSource =>
      ({ ...record, discovery: { ...record.discovery, whenToUse: [line] } });
    const one = says(member('q_one', {}, []), 'One is wanted.');
    const two = says(member('q_two', {}, []), 'Two is wanted.');
    const old = says(member('legacy_extra', {}, []), 'Callers know the old name.');
    const spec: FoldSpec = { primary: 'q_one', selector: 'which', summary: 's', members: { one: 'q_one', two: 'q_two' }, aliasMembers: ['legacy_extra'] };
    // Its line is the default variant's: left bare, it showed in the other variant's own describe too.
    const record = applyFolds([one, two, old], [spec], 'system_control')[0] as CapabilityRecordSource;
    expect(record.discovery.whenToUse).toEqual(['which=one: One is wanted.', 'which=two: Two is wanted.', 'which=one: Callers know the old name.']);
    // An old name that runs what the other variant runs must say so (the map form), or it reads as the default.
    const twin: CapabilityRecordSource = { ...old, routing: { ...old.routing, dispatchAction: two.routing.dispatchAction } };
    expect(() => applyFolds([one, two, twin], [spec], 'system_control')).toThrow(/dispatches as 'q_two' does/);
  });

  it('lets a pinned alias member with no record of its own stand in with the member its pin selects', () => {
    // A name callers invent for one variant (connect_nodes for edit_graph's connect_pins) has no authored record.
    const record = foldTwo({}, {}, [], { ...FOLD, aliasMembers: { two: 'invented_name' } });
    expect(record.legacyIds.find((legacy) => String(legacy.action) === 'invented_name')?.folded).toEqual({ which: 'two' });
    expect(() => createCapabilityRecord(record)).not.toThrow();
  });

  it('drops member use-guidance that points at a variant of the folded record itself', () => {
    const folded = applyFolds(
      [
        member('q_one', {}, [], undefined, ['A node must be created (use q_two).', 'Links must be broken (use break_links).']),
        member('q_two', {}, [], undefined, ['Use query to avoid alias normalization.', 'Querying every actor is slow; filter first.']),
      ],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(folded.discovery.whenNotToUse).toEqual(['which=one: Links must be broken (use break_links).', 'which=two: Querying every actor is slow; filter first.']);
  });

  it('names the variants a guidance line is about, and leaves a line every variant shares bare', () => {
    const folded = applyFolds(
      [
        member('q_one', {}, [], undefined, ['PIE is already running.', 'Nothing is open.']),
        member('q_two', {}, [], undefined, ['Nothing is open.']),
      ],
      [FOLD],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(folded.discovery.whenNotToUse).toEqual(['which=one: PIE is already running.', 'Nothing is open.']);
  });

  it("adds a spec's own topics to its members' topics instead of replacing them", () => {
    const withTopics = (action: string, topics: readonly string[]): CapabilityRecordSource => {
      const record = member(action, {}, []);
      return { ...record, discovery: { ...record.discovery, topics: [...topics] } };
    };
    const folded = applyFolds(
      [withTopics('q_one', ['press play', 'q_two']), withTopics('q_two', ['stop game'])],
      [{ ...FOLD, topics: ['play in editor'] }],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(folded.discovery.topics).toEqual(['query', 'play in editor', 'press play', 'stop game']);
  });

  it('byName derives selector values from the actions themselves', () => {
    expect(byName(['a', 'b'])).toEqual({ a: 'a', b: 'b' });
  });
});

// The gateway reads an alias's variant off the pair carrying it: gathered on the folded record alone, an alias a
// member declared (blueprint.add_component_to_blueprint, add_scs_component's) ran the family's primary, or was
// refused for a selector edit_scs requires.
describe('an alias a folded member declared names that member', () => {
  const aliased = (action: string, aliases: readonly string[]): CapabilityRecordSource => ({
    ...member(action, {}, []),
    aliases: aliases.map((alias) => CapabilityAliasSchema.parse(alias)),
  });
  const pairOf = (record: CapabilityRecordSource, action: string) =>
    record.legacyIds.find((legacy) => String(legacy.action) === action);

  it('rides on that member\'s pair beside its pins', () => {
    const record = applyFolds([aliased('q_one', []), aliased('q_two', ['system_control.find_two'])], [FOLD], 'system_control')[0] as CapabilityRecordSource;
    expect(pairOf(record, 'q_two')).toEqual({ tool: 'system_control', action: 'q_two', folded: { which: 'two' }, aliases: ['system_control.find_two'] });
    expect(pairOf(record, 'q_one')?.aliases).toBeUndefined();
    expect(record.aliases.map(String)).toContain('system_control.find_two');
    expect(() => createCapabilityRecord(record)).not.toThrow();
  });

  it('leaves the primary member\'s aliases on the record alone: they run the primary already', () => {
    const record = applyFolds(
      [aliased('q_one', ['system_control.find_one']), aliased('q_two', [])],
      [{ ...FOLD, primary: 'q_one' }],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(record.legacyIds[0]?.aliases).toBeUndefined();
    expect(record.aliases.map(String)).toContain('system_control.find_one');
  });

  it('gives a name standing in with another member\'s record none of that member\'s aliases', () => {
    const record = applyFolds(
      [aliased('q_one', []), aliased('q_two', ['system_control.find_two'])],
      [{ ...FOLD, aliasMembers: { two: 'invented_name' } }],
      'system_control',
    )[0] as CapabilityRecordSource;
    expect(pairOf(record, 'invented_name')?.aliases).toBeUndefined();
    expect(pairOf(record, 'q_two')?.aliases?.map(String)).toEqual(['system_control.find_two']);
  });

  it('is refused on a pair when the record does not carry the alias, or on the primary pair', () => {
    const record = applyFolds([aliased('q_one', []), aliased('q_two', ['system_control.find_two'])], [FOLD], 'system_control')[0] as CapabilityRecordSource;
    expect(() => createCapabilityRecord({ ...record, aliases: [] })).toThrow(/only a folded pair carries aliases/);
    const onPrimary = record.legacyIds.map((legacy, position) => (position === 0 ? { ...legacy, aliases: record.aliases } : legacy));
    expect(() => createCapabilityRecord({ ...record, legacyIds: onPrimary })).toThrow(/only a folded pair carries aliases/);
  });

  it('reaches the shipped catalog: every alias a non-primary member declared is on that member\'s pair', () => {
    const family = new Map(ALL_CAPABILITY_RECORDS.flatMap((record) => record.aliases.map((alias) => [String(alias), record] as const)));
    const misrouted: string[] = [];
    for (const source of ALL_UNFOLDED_CAPABILITY_SOURCES) {
      const action = String(source.legacyIds[0]?.action);
      for (const alias of source.aliases.map(String)) {
        const record = family.get(alias);
        if (record === undefined || record.legacyIds.length < 2) continue;
        const carrier = record.legacyIds.find((legacy) => legacy.aliases?.map(String).includes(alias));
        const expected = String(record.legacyIds[0]?.action) === action ? undefined : action;
        if ((carrier === undefined ? undefined : String(carrier.action)) !== expected) misrouted.push(`${alias} (${action})`);
      }
    }
    expect(misrouted).toEqual([]);
    const scs = ALL_CAPABILITY_RECORDS.find((record) => String(record.id) === 'blueprint.edit_scs');
    expect(scs === undefined ? undefined : pairOf(scs, 'add_scs_component')).toMatchObject({
      folded: { edit: 'add_scs_component' }, aliases: ['blueprint.add_component_to_blueprint'],
    });
  });
});

// A cap of 6 lines per list cut a 13-variant family to the guidance of its first 6 variants.
describe('a folded family keeps every variant\'s guidance', () => {
  it('struct.edit_struct lists a line for more than six of its variants', async () => {
    const { capabilityIndex } = await import('../support/capability-index.js');
    const record = capabilityIndex().records.find((entry) => String(entry.id) === 'struct.edit_struct');
    expect(record?.discovery.whenToUse.length).toBeGreaterThan(6);
  });
});
