#!/usr/bin/env node
// Big results kept as handles (system_control query_result): a list too large for one reply comes back paged with
// page.handle and page.schema, and query_result filters, sorts, groups, aggregates and diffs the kept rows without the
// list running again. A folder of materials and one texture is listed under a small options.maxReplyChars, so the
// reply pages; a material is added and the folder listed again, and the two handles are compared.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/QueryResult_${ts}`;
const SMALL = { maxReplyChars: 2000 };
const material = (i) => ({ scenario: `Setup: material ${i}`, toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_Query_${i}_${ts}`, path: FOLDER }, expected: 'success' });

const testCases = [
  { scenario: 'Setup: folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: FOLDER }, expected: 'success|already exists' },
  ...[1, 2, 3, 4, 5, 6, 7, 8].map(material),
  { scenario: 'Setup: a noise texture beside them', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: `T_Query_${ts}`, path: FOLDER, width: 16, height: 16 }, expected: 'success' },
  { scenario: 'READ: the folder lists in pages, with a handle and the columns', toolName: 'manage_asset', arguments: { action: 'list', path: FOLDER, recursive: false }, options: SMALL, expected: 'success',
    captureResult: { key: 'before', fromField: 'page.handle' },
    assertions: [
      { path: 'structuredContent.page.total', equals: 9, label: 'every asset is kept' },
      { path: 'structuredContent.page.cursor', exists: true, label: 'the reply is one page of several' },
      { path: 'structuredContent.page.handle', exists: true, label: 'the kept rows have a handle' },
      { path: 'structuredContent.page.schema', includesObject: { name: 'class', type: 'text' }, label: 'the first page names the columns' },
      { path: 'structuredContent.page.queryCall.action', equals: 'query_result', label: 'and the call that asks the kept rows' },
    ] },
  { scenario: 'READ: query_result filters the kept rows', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', where: [{ field: 'class', op: 'contains', value: 'Material' }], orderBy: [{ field: 'name', descending: true }], fields: ['name'], limit: 3 }, expected: 'success',
    assertions: [
      { path: 'structuredContent.data.total', equals: 9, label: 'the table holds the whole list' },
      { path: 'structuredContent.data.matched', equals: 8, label: 'the eight materials match' },
      { path: 'structuredContent.data.returned', equals: 3, label: 'one page of the matches' },
      { path: 'structuredContent.data.truncated', equals: true, label: 'more match than were returned' },
      { path: 'structuredContent.data.rows.0.name', equals: `M_Query_8_${ts}`, label: 'sorted by name, last first' },
      { path: 'structuredContent.data.stale', equals: false, label: 'nothing changed since the list' },
    ] },
  { scenario: 'READ: query_result counts per class', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', groupBy: 'class', aggregates: [{ op: 'count' }] }, expected: 'success',
    assertions: [
      { path: 'structuredContent.data.groupCount', equals: 2, label: 'materials and a texture' },
      { path: 'structuredContent.data.groups', includesObject: { value: '/Script/Engine.Material', count: 8 }, label: 'eight materials' },
    ] },
  { scenario: 'READ: query_result takes a Datalog rule', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', rule: 'pick(r) :- t(r, "name", n), contains("_3_", n).' }, expected: 'success',
    assertions: [{ path: 'structuredContent.data.matched', equals: 1, label: 'the rule picks one row' }] },
  { scenario: 'READ: query_result answers at once a pattern a backtracking matcher runs on for ever', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', where: [{ field: 'name', op: 'matches', value: '(\\w+)+!' }] }, expected: 'success',
    assertions: [{ path: 'structuredContent.data.matched', equals: 0, label: 'no name ends in !' }] },
  { scenario: 'READ: query_result matches a pattern over the whole name', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', where: [{ field: 'name', op: 'matches', value: 'M_Query_[0-9]+_[0-9]+' }] }, expected: 'success',
    assertions: [{ path: 'structuredContent.data.matched', equals: 8, label: 'the eight materials' }] },
  { scenario: 'ERROR: query_result refuses a pattern with a backreference', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', where: [{ field: 'name', op: 'matches', value: '(M)\\1' }] }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses a rule that counts up without end (past its step budget)', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', rule: '.decl c(x: number)\nc(0).\nc(x + 1) :- c(x).\npick(r) :- row(r), c(r).' }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses a rule that counts up through a sum of 1000 each round (past its step budget)', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', rule: `.decl c(x: number)\nc(0).\nc(x${' + 1'.repeat(1000)}) :- c(x).\npick(r) :- row(r), c(r).` }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses a rule that copies a long text each round (past its step budget)', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', rule: '.decl s(x: symbol)\ns("ab").\ns(cat(x, x)) :- s(x), strlen(x) < 100000.\n.decl c(i: number, y: symbol)\nc(0, y) :- s(y), strlen(y) >= 100000.\nc(i + 1, cat(y, "")) :- c(i, y).\npick(r) :- row(r), c(r, _).' }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses an op the column cannot take', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', where: [{ field: 'name', op: 'gt', value: 3 }] }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses a rule that derives a relation the rows fill', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', rule: 't(r, "name", "x") :- row(r). pick(r) :- row(r).' }, expected: 'error|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses an unknown handle', toolName: 'system_control', arguments: { action: 'query_result', handle: '00000000-0000-0000-0000-000000000000' }, expected: 'error|RESULT_HANDLE_EXPIRED' },
  { scenario: 'ERROR: query_result refuses a limit over 500 instead of cutting it', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', limit: 501 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: query_result refuses a fifth sort key', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', orderBy: ['name', 'class', 'path', 'size', 'name'].map((field) => ({ field })) }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: query_result refuses a fractional offset', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}', offset: 1.5 }, expected: 'error|INVALID_PARAMETER_TYPE|INVALID_QUERY' },
  { scenario: 'ERROR: query_result refuses a handle longer than any it gives', toolName: 'system_control', arguments: { action: 'query_result', handle: 'h'.repeat(65) }, expected: 'error|OUT_OF_RANGE' },
  material(9),
  { scenario: 'READ: the folder listed again', toolName: 'manage_asset', arguments: { action: 'list', path: FOLDER, recursive: false }, options: SMALL, expected: 'success',
    captureResult: { key: 'after', fromField: 'page.handle' },
    assertions: [{ path: 'structuredContent.page.total', equals: 10, label: 'the new material is listed' }] },
  { scenario: 'READ: query_result diffs the two lists', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:after}', diff: { against: '${captured:before}', key: 'name' } }, expected: 'success',
    assertions: [
      { path: 'structuredContent.data.diff.addedCount', equals: 1, label: 'one asset added' },
      { path: 'structuredContent.data.diff.removedCount', equals: 0, label: 'none removed' },
      { path: 'structuredContent.data.diff.added', includes: `M_Query_9_${ts}`, label: 'the one created between the lists' },
    ] },
  { scenario: 'READ: the first handle is stale once the folder changed', toolName: 'system_control', arguments: { action: 'query_result', handle: '${captured:before}' }, expected: 'success',
    assertions: [{ path: 'structuredContent.data.stale', equals: true, label: 'the asset registry changed since' }] },
  { scenario: 'Cleanup: folder', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('query-result', testCases, {});
