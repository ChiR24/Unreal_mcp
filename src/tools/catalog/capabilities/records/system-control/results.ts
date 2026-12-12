/**
 * Big results kept as handles: a list too large for one reply is kept in the plugin as a typed table
 * (MCP/Execute/Results), and query_result filters, sorts, groups, aggregates or diffs it on the Datalog engine without
 * the call running again. The plugin's Domains/SystemControl/Results holds the handler.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const ALL_STATES = ['edit', 'pie', 'simulate'] as const;
const SCALAR = { type: ['string', 'number', 'boolean'] } as const;

export const RESULT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT,
    action: 'query_result',
    domain: 'diagnostics',
    family: 'results',
    editorStates: ALL_STATES,
    topics: ['query a big result', 'filter a long list', 'result handle', 'count by class', 'group results', 'compare two results', 'diff two lists', 'rest of a truncated list', 'page handle', 'sum a field over results'],
    summary: 'Query a result too large to send whole, by the handle its reply gave (page.handle, with page.schema naming its columns and their types): where filters rows (all must hold; ops eq, ne, lt, le, gt, ge on numbers, contains (text, case-blind, or a list\'s element), matches (a regular expression over the whole text; no backreferences, lookaround or flags), in (any of a list), exists, missing), a field one object down named field.inner (location.x); rule adds Soufflé Datalog rules over row(r), t(r, field, text), n(r, field, number) and e(r, field, listElement) that derive pick(r), for joins or anything where cannot say. orderBy sorts, fields picks the fields each row shows, offset and limit (default 50, at most 500) page; groupBy with aggregates (count, sum, min, max, mean of a number field) counts instead of listing; diff {against: a second handle, key: the field naming a row in both} lists rows added, removed and changed (which fields). Nothing runs again: matched and total are exact, and stale with changedSince says what changed in the editor (selection, level, assetRegistry, package) since the result was made. A handle lasts 30 minutes after its last use, within a memory budget (RESULT_HANDLE_EXPIRED: run the call again; a list larger than the whole budget gets no handle), and only for the caller that made it while it may still make that call (RESULT_HANDLE_FORBIDDEN, also after a scope, project or path is taken from it). INVALID_QUERY names a malformed where, orderBy, fields, aggregates or diff, a fractional offset or limit, an op the column\'s type cannot take, a rule or pattern that does not load, or a query that goes past 40,000,000 steps of work, 1,000,000 derived facts or 16,000,000 characters of new text (a rule that derives without end, a join of every row with every row); OUT_OF_RANGE a limit, offset, count or length past its bound.',
    whenToUse: [
      'A reply came back paged (page.handle) and you need only some rows, a count per kind, or totals, not every page.',
      'Two calls listed the same things before and after a change, and you need what was added, removed or changed.',
    ],
    whenNotToUse: [
      'Reading the next page in order: send page.nextCall.',
      'A fresh answer after the level changed: run the original call again (stale says when).',
    ],
    inputProps: {
      handle: { type: 'string', maxLength: 64, description: 'page.handle from the reply that made the result.' },
      where: {
        type: 'array', maxItems: 32, description: 'Conditions, all of which a row must meet.',
        items: { type: 'object', additionalProperties: false, required: ['field'], properties: {
          field: { type: 'string', description: 'A column of page.schema, e.g. class or location.z.' },
          op: { type: 'string', enum: ['eq', 'ne', 'lt', 'le', 'gt', 'ge', 'contains', 'matches', 'in', 'exists', 'missing'], description: 'Default eq.' },
          value: { type: ['string', 'number', 'boolean', 'array'], items: SCALAR, description: 'A string, number or bool; for in, an array of them.' },
        } },
      },
      rule: { type: 'string', maxLength: 8000, description: 'Soufflé rules deriving pick(r) from row, t, n and e (and relations you .decl), e.g. pick(r) :- t(r, "class", c), contains("Light", c), n(r, "location.z", z), z > 500.0.' },
      orderBy: { type: 'array', maxItems: 4, items: { type: 'object', additionalProperties: false, required: ['field'], properties: { field: { type: 'string' }, descending: { type: 'boolean' } } }, description: 'Sort keys, first first; numbers by value, text case-blind, missing last.' },
      fields: { type: 'array', items: { type: 'string' }, maxItems: 32, description: 'Fields each row shows (dotted ones too); default the whole row.' },
      offset: { type: 'integer', minimum: 0, description: 'Matching rows to skip.' },
      limit: { type: 'integer', minimum: 0, maximum: 500, description: 'Rows (and groups, and diff entries) to return; default 50.' },
      groupBy: { type: 'string', description: 'Count rows per value of this field, most first.' },
      aggregates: { type: 'array', maxItems: 8, items: { type: 'object', additionalProperties: false, required: ['op'], properties: { op: { type: 'string', enum: ['count', 'sum', 'min', 'max', 'mean'] }, field: { type: 'string', description: 'A number field (not for count).' } } }, description: 'Per group with groupBy, else over every matching row.' },
      diff: { type: 'object', additionalProperties: false, required: ['against', 'key'], properties: { against: { type: 'string', maxLength: 64, description: 'The handle of the result to compare with (the earlier one).' }, key: { type: 'string', description: 'The field that names a row in both, e.g. name or path.' } }, description: 'Compare this result with another: where applies to both.' },
    },
    required: ['handle'],
    outputProps: {
      handle: { type: 'string' },
      capability: { type: 'string', description: 'The call that made the result.' },
      field: { type: 'string', description: 'Its reply field the rows came from.' },
      total: { type: 'integer', description: 'Rows in the result.' },
      matched: { type: 'integer', description: 'Rows every condition holds for.' },
      rows: { type: 'array', items: { 'x-unreal-reflection-boundary': true }, description: 'The matching rows, sorted and paged.' },
      offset: { type: 'integer' },
      returned: { type: 'integer' },
      truncated: { type: 'boolean', description: 'More rows match than were returned (raise offset).' },
      schema: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { name: { type: 'string' }, type: { type: 'string', enum: ['text', 'number', 'bool', 'list', 'json'] }, present: { type: 'integer' } } }, description: 'The columns and how many rows carry each.' },
      groupBy: { type: 'string' },
      groupCount: { type: 'integer' },
      groups: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'value, count and each aggregate as op(field).' },
      groupsTruncated: { type: 'boolean' },
      aggregates: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Without groupBy: each aggregate over the matching rows, as op(field).' },
      diff: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'key, addedCount, removedCount, changedCount, added, removed, changed ([{key, fields}]), truncated, duplicateKeys.' },
      stale: { type: 'boolean', description: 'The editor changed since the result (or the one compared with) was made.' },
      changedSince: { type: 'array', items: { type: 'string' }, description: 'Which states changed: selection, level, assetRegistry, package.' },
      madeAt: { type: 'string' },
      queryMs: { type: 'number' },
    },
    outputRequired: ['handle', 'total', 'matched', 'rows', 'stale'],
    effect: 'read',
    dispatchAction: 'query_result',
    exampleInput: { action: 'query_result', handle: '3F2A9C1E-7B44-4C0A-8E1F-3B62D9C7E10B', where: [{ field: 'class', op: 'contains', value: 'Light' }], groupBy: 'class', aggregates: [{ op: 'max', field: 'location.z' }] },
    exampleOutput: { success: true, message: '212 of 5130 rows match.', handle: '3F2A9C1E-7B44-4C0A-8E1F-3B62D9C7E10B', total: 5130, matched: 212, rows: [], groupBy: 'class', groupCount: 3, groups: [{ value: 'PointLight', count: 180, 'max(location.z)': 1240 }], stale: false, changedSince: [] },
  }),
];
