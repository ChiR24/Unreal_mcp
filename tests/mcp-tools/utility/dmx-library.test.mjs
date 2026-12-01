#!/usr/bin/env node
/**
 * DMX library integration tests: patch_dmx_fixtures makes a library and patches a rig in console order, adds to it,
 * refuses a rig that cannot fit without changing anything, and verify_dmx_library reads it back.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Dmx_${ts}`;
const LIB = `${FOLDER}/DL_Rig`;

const testCases = [
  { scenario: 'ERROR: verify_dmx_library on a library that is not there', toolName: 'manage_sequence', arguments: { action: 'verify_dmx_library', libraryPath: `${FOLDER}/Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: patch_dmx_fixtures with a fixture type the library lacks', toolName: 'manage_sequence', arguments: { action: 'patch_dmx_fixtures', libraryPath: LIB, fixtures: [{ fixtureType: 'Moving Head' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: patch_dmx_fixtures makes the library and patches a rig in order', toolName: 'manage_sequence', arguments: { action: 'patch_dmx_fixtures', libraryPath: LIB, fixtures: [
    { channels: 16, count: 24, name: 'Wash' }, { channels: 20, count: 8, name: 'Spot' }, { channels: 7, count: 3, name: 'Par' }] },
    // The 35 placed rows run past the default page; the whole rig is read in one reply.
    options: { maxReplyChars: 30000 }, expected: 'success', captureResult: [
    { key: 'spot1Path', fromField: 'result.placed', where: { path: 'name', equals: 'Spot 1' }, selectField: 'objectPath' },
    { key: 'spot6Path', fromField: 'result.placed', where: { path: 'name', equals: 'Spot 6' }, selectField: 'objectPath' }], assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'no clash' },
    { path: 'structuredContent.result.created', equals: true, label: 'made' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
    { path: 'structuredContent.result.rows', includesObject: { universe: 1, patches: 30, channelsUsed: 504, largestGap: 8 }, label: '24 washes and 6 spots fill universe 1 to 504' },
    { path: 'structuredContent.result.placed', includesObject: { name: 'Spot 7', universe: 2, address: 1 }, label: 'the seventh spot starts universe 2' },
    { path: 'structuredContent.result.placed', includesObject: { name: 'Par 1', universe: 2, address: 41 }, label: 'the pars follow, never back in universe 1' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'no_ports' }, label: 'a new library sends on no port yet' }] },
  { scenario: 'UPDATE: patch_dmx_fixtures adds two of a type already there, from universe 3', toolName: 'manage_sequence', arguments: { action: 'patch_dmx_fixtures', libraryPath: LIB, fixtures: [{ fixtureType: 'Generic 16ch', mode: 0, count: 2, name: 'Blinder' }], firstUniverse: 3, maxUniverse: 4, repatch: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.created', equals: false, label: 'the same library' },
    { path: 'structuredContent.result.placed', includesObject: { name: 'Blinder 2', universe: 3, address: 17 }, label: 'placed in universe 3' },
    { path: 'structuredContent.result.moved', length: 0, label: 'a clean rig has nothing to move' },
    { path: 'structuredContent.result.fixtureTypes', equals: 3, label: 'the generic type reused' }] },
  { scenario: 'ERROR: patch_dmx_fixtures refuses a rig that does not fit', toolName: 'manage_sequence', arguments: { action: 'patch_dmx_fixtures', libraryPath: LIB, fixtures: [{ channels: 512, count: 70 }] }, expected: 'error|NO_ROOM' },
  { scenario: 'READ: verify_dmx_library finds the rig as it was', toolName: 'manage_sequence', arguments: { action: 'verify_dmx_library', libraryPath: LIB }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.patches', equals: 37, label: 'the refused rig changed nothing' },
    { path: 'structuredContent.result.universes', equals: 3, label: 'three universes' }] },
  // A patch moved by hand: Spot 1 onto Wash 3 and 4's channels, Spot 6 past the universe's last channel.
  { scenario: 'Setup: Spot 1 moved onto channel 40', toolName: 'inspect', arguments: { action: 'set_property', objectPath: '${captured:spot1Path}', propertyName: 'StartingChannel', value: 40 }, expected: 'success' },
  { scenario: 'Setup: Spot 6 moved to channel 509', toolName: 'inspect', arguments: { action: 'set_property', objectPath: '${captured:spot6Path}', propertyName: 'StartingChannel', value: 509 }, expected: 'success' },
  { scenario: 'READ: verify_dmx_library finds the clash and the patch past the end', toolName: 'manage_sequence', arguments: { action: 'verify_dmx_library', libraryPath: LIB }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'overlap', count: 2 }, label: 'Spot 1 shares channels with Wash 3 and Wash 4' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'past_end', count: 1 }, label: 'Spot 6 runs past channel 512' }] },
  { scenario: 'Cleanup: the library', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('dmx-library', testCases, { absentOn: ['DMX_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED'] });
