#!/usr/bin/env node
/**
 * preflight_submit integration tests. With the Subversion provider on (the project inside a working copy), new assets
 * made with the tools are marked for add and make the change: a material and its instance added together are clean,
 * the instance's parent in its blast radius; the instance alone, named as the change, is blocked by its parent left
 * out; the parent alone, named as one package, is clean. Roots that are not content paths, a budget past the most, and
 * named packages that do not exist or lie outside paths are refused.
 *
 * A teammate's newer revision on the server and a lock another user holds need a second user, so they run outside
 * this suite.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/PreflightTest_${ts}`;
const R = 'structuredContent.result';
const SVN = 'Setup: the Subversion provider';

const testCases = [
  { scenario: 'Setup: note the provider in use', toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable' }, expected: 'success', captureResult: { key: 'priorProvider', fromField: 'result.provider' } },
  { scenario: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: 'Subversion' }, expected: 'success' },
  { scenario: 'Setup: a material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Pf', path: DIR }, expected: 'success' },
  { scenario: 'Setup: an instance of it', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: 'MI_Pf', parentMaterial: `${DIR}/M_Pf`, savePath: DIR }, expected: 'success' },

  { scenario: 'PREFLIGHT: both added, clean', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'clean' },
    { path: `${R}.provider`, equals: 'Subversion', label: 'through Subversion' },
    { path: `${R}.change`, length: 2, label: 'two files' },
    { path: `${R}.change`, includesObject: { package: `${DIR}/MI_Pf`, op: 'add' }, label: 'the instance added' },
    { path: `${R}.blastRadius`, includes: `${DIR}/MI_Pf`, label: 'the instance in the blast radius' },
    { path: `${R}.headsUnread`, equals: 0, label: 'an added file has no head to read' }] },
  { scenario: 'PREFLIGHT: the instance alone leaves its new parent out', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], packages: [`${DIR}/MI_Pf`] }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'blocked', label: 'blocked' },
    { path: `${R}.conflicts`, includesObject: { kind: 'missing_dependency', package: `${DIR}/MI_Pf`, other: `${DIR}/M_Pf` }, label: 'the parent left out' }] },
  { scenario: 'PREFLIGHT: the parent alone, named as one package, needs nothing left out', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], package: `${DIR}/M_Pf` }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'clean', label: 'clean' },
    { path: `${R}.change`, length: 1, label: 'one file' },
    { path: `${R}.change`, includesObject: { package: `${DIR}/M_Pf`, op: 'add' }, label: 'the parent added' }] },
  { scenario: 'ERROR: a root that is not a content path', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: ['Game Stuff'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a budget past the most (the schema refuses it)', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], budgetSeconds: 121 }, expected: 'error|OUT_OF_RANGE', assertions: [
    { path: 'structuredContent.message', includes: 'budgetSeconds must be <= ', label: 'names the budget' }] },
  { scenario: 'ERROR: a named package that does not exist', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [DIR], packages: [`${DIR}/M_None`] }, expected: 'error|ASSET_NOT_FOUND', timeoutMs: 30000 },
  { scenario: 'ERROR: a named package outside paths', toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [`${DIR}/Empty`], packages: [`${DIR}/M_Pf`] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: `${DIR}/M_Pf lies outside paths (${DIR}/Empty)`, label: 'names the package and the roots' }] },

  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the provider in use before', dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'enable', provider: '${captured:priorProvider}' }, expected: 'success' },
];

await runToolTests('submit-preflight', testCases);
