#!/usr/bin/env node
/**
 * preflight_submit integration tests. With the Subversion provider on (the project inside a working copy), new assets
 * made with the tools are marked for add and make the change: a material and its instance added together are clean,
 * the instance's parent in its blast radius; the instance alone, named as the change, is blocked by its parent left
 * out; the parent alone, named as one package, is clean. Roots that are not content paths, a budget past the most, and
 * named packages that do not exist or lie outside paths are refused.
 *
 * A teammate's newer revision: an instance and two materials are submitted, the instance reparented onto the material
 * to be deleted and submitted again (the newer revision on the server), and this working copy is put back to the
 * revision before it (svn update -r PREV) with that material deleted here. Only the head revision read from the server
 * shows the instance still using it: read, the delete is blocked; past a budget of 0, or with no svn command line on the
 * PATH to read it with, the head is unread and the verdict is unchecked, never clean. A lock another user holds needs
 * a second user and runs outside this suite.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/PreflightTest_${ts}`;
const TEAM = `/Game/PreflightTeam_${ts}`;
const KEEP = `${TEAM}/M_PfKeep`;
const OLD = `${TEAM}/M_PfOld`;
const CRATE = `${TEAM}/MI_PfCrate`;
const R = 'structuredContent.result';
const SVN = 'Setup: the Subversion provider';
const SUBMITTED = 'Setup: the team folder submitted';

// The svn command line on the team folder of the project's working copy; a command that fails raises.
const SVN_PY = `
import os, shutil, subprocess, unreal
TEAM = os.path.join(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir()), 'PreflightTeam_${ts}')
def svn(*args, check=True):
    exe = shutil.which('svn')
    if not exe:
        raise RuntimeError('no svn command line on the PATH')
    done = subprocess.run([exe, *args, '--non-interactive'], capture_output=True, text=True)
    if check and done.returncode != 0:
        raise RuntimeError('svn ' + ' '.join(args) + ': ' + done.stderr)
    return done.returncode == 0
`;
const BEHIND_PY = `${SVN_PY}
svn('update', '-r', 'PREV', os.path.join(TEAM, 'MI_PfCrate.uasset'))
svn('delete', os.path.join(TEAM, 'M_PfOld.uasset'))
print('behind and deleting')
`;
const HIDE_SVN_PY = `
import os, shutil
os.environ['MCP_PF_PATH'] = os.environ.get('PATH', '')
os.environ['PATH'] = os.pathsep.join(d for d in os.environ['MCP_PF_PATH'].split(os.pathsep) if not any(os.path.isfile(os.path.join(d, n)) for n in ('svn', 'svn.exe')))
if shutil.which('svn'):
    raise RuntimeError('svn is still on the PATH')
print('svn off the PATH')
`;
const RESTORE_PATH_PY = `
import os
if 'MCP_PF_PATH' in os.environ:
    os.environ['PATH'] = os.environ.pop('MCP_PF_PATH')
print('PATH as it was')
`;
// Back at head before the editor deletes the assets (a delete behind the server cannot be committed), then the folder's
// removal committed, so the repository keeps none of this run. A folder only added (its submit failed) is reverted and
// has nothing to commit.
const TEAM_AT_HEAD_PY = `${SVN_PY}
if svn('info', TEAM, check=False):
    svn('revert', '-R', TEAM)
if svn('info', TEAM, check=False):
    svn('update', TEAM)
print('at head')
`;
const TEAM_REMOVED_PY = `${SVN_PY}
if svn('info', TEAM, check=False):
    svn('delete', '--force', TEAM)
if svn('info', TEAM, check=False):
    svn('commit', '-m', 'preflight suite: its team folder removed', TEAM)
print('removed')
`;

const testCases = [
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

  // A teammate's newer revision of an instance, using a material this copy deletes.
  { scenario: 'Setup: the material to be deleted', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_PfOld', path: TEAM }, expected: 'success' },
  { scenario: 'Setup: the material kept', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_PfKeep', path: TEAM }, expected: 'success' },
  { scenario: 'Setup: an instance of the material kept', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: 'MI_PfCrate', parentMaterial: KEEP, savePath: TEAM }, expected: 'success' },
  { scenario: SUBMITTED, dependsOn: SVN, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'submit', paths: [OLD, KEEP, CRATE], description: 'preflight suite: a crate and its materials' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: the instance checked out', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'checkout', paths: [CRATE] }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: the instance moved onto the material to be deleted', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'reparent_instance', assetPath: CRATE, parentPath: OLD }, expected: 'success' },
  { scenario: 'Setup: that revision submitted (the newer revision on the server)', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'source_control', sourceControlOp: 'submit', paths: [CRATE], description: 'preflight suite: the crate on the old material' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: this copy back a revision, deleting the material', dependsOn: SUBMITTED, toolName: 'system_control', arguments: { action: 'execute_python', code: BEHIND_PY }, expected: 'success', timeoutMs: 30000 },

  { scenario: 'PREFLIGHT: the head read, the delete breaks the newer revision', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [TEAM] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'blocked', label: 'blocked' },
    { path: `${R}.change`, includesObject: { package: OLD, op: 'delete' }, label: 'the material deleted' },
    { path: `${R}.conflicts`, includesObject: { kind: 'deleted_while_referenced', package: CRATE, other: OLD }, label: 'the server\'s instance still uses it' },
    { path: `${R}.headsRead`, equals: 1, label: 'the instance\'s head read' },
    { path: `${R}.headsUnread`, equals: 0, label: 'none unread' }] },
  { scenario: 'PREFLIGHT: a budget of 0 reads no head, and is not clean', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [TEAM], budgetSeconds: 0 }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: `${R}.verdict`, equals: 'unchecked', label: 'unchecked' },
    { path: `${R}.conflicts`, length: 0, label: 'the break not seen' },
    { path: `${R}.warnings`, includesObject: { kind: 'head_unread', package: CRATE, why: 'not fetched within budget (budgetSeconds 0)' }, label: 'the instance\'s head unread, within budget' },
    { path: `${R}.headsRead`, equals: 0, label: 'none read' },
    { path: `${R}.headsUnread`, equals: 1, label: 'one unread' },
    { path: `${R}.budgetSeconds`, equals: 0, label: 'the budget' },
    { path: `${R}.secondsSpent`, lte: 10, label: 'answers without waiting on a head' }] },
  { scenario: 'Setup: no svn command line on the PATH', dependsOn: SUBMITTED, toolName: 'system_control', arguments: { action: 'execute_python', code: HIDE_SVN_PY }, expected: 'success' },
  { scenario: 'PREFLIGHT: the newer revision unreadable, not clean', dependsOn: SUBMITTED, toolName: 'manage_asset', arguments: { action: 'preflight_submit', paths: [TEAM] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'unchecked', label: 'unchecked' },
    { path: `${R}.conflicts`, length: 0, label: 'the break not seen' },
    { path: `${R}.warnings`, includesObject: { kind: 'head_unread', package: CRATE, why: 'it is behind the server, and no svn command line is on the PATH to read the head with' }, label: 'the instance\'s head unread, with why' },
    { path: `${R}.headsUnread`, equals: 1, label: 'one unread' }] },

  { scenario: 'Cleanup: svn back on the PATH', toolName: 'system_control', arguments: { action: 'execute_python', code: RESTORE_PATH_PY }, expected: 'success' },
  { scenario: 'Cleanup: the team folder back at head', dependsOn: SVN, toolName: 'system_control', arguments: { action: 'execute_python', code: TEAM_AT_HEAD_PY }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Cleanup: the team assets', toolName: 'manage_asset', arguments: { action: 'delete', path: TEAM, force: true }, expected: 'success|not found', timeoutMs: 30000 },
  { scenario: 'Cleanup: the team folder off the server', dependsOn: SVN, toolName: 'system_control', arguments: { action: 'execute_python', code: TEAM_REMOVED_PY }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('submit-preflight', testCases);
