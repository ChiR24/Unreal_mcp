#!/usr/bin/env node
/**
 * nDisplay config integration tests: make_ndisplay_config builds a tiled wall (one node per panel, a Mesh viewport
 * on each panel, nodes spread over the hosts) that verify_ndisplay_config passes, both as the asset and as the root
 * actor placed in the level.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/NDisplay_${ts}`;
const ACTOR = `NDC_Wall_${ts}`;

const testCases = [
  { scenario: 'ERROR: verify_ndisplay_config on an asset that is not there', toolName: 'manage_sequence', arguments: { action: 'verify_ndisplay_config', assetPath: `${FOLDER}/Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: verify_ndisplay_config on an actor that is not there', toolName: 'manage_sequence', arguments: { action: 'verify_ndisplay_config', actorName: `${ACTOR}_Missing` }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: make_ndisplay_config with too many columns', toolName: 'manage_sequence', arguments: { action: 'make_ndisplay_config', columns: 40, path: FOLDER }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: make_ndisplay_config with panels too small', toolName: 'manage_sequence', arguments: { action: 'make_ndisplay_config', panelSizeCm: { x: 5, y: 300 }, path: FOLDER }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: make_ndisplay_config builds a 3x2 wall on two hosts and places it', toolName: 'manage_sequence', arguments: {
    action: 'make_ndisplay_config', columns: 3, rows: 2, panelSizeCm: { x: 250, y: 200 }, resolution: { x: 1280, y: 720 }, hosts: ['10.0.0.11', '10.0.0.12'],
    distanceCm: 800, path: FOLDER, name: 'NDC_Wall', actorName: ACTOR, location: { x: 30000, y: 30000, z: 0 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the wall passes the checks' },
    { path: 'structuredContent.result.panels', equals: 6, label: 'six panels' },
    { path: 'structuredContent.result.nodes', equals: 6, label: 'one node per panel' },
    { path: 'structuredContent.result.viewports', equals: 6, label: 'one viewport per node' },
    { path: 'structuredContent.result.wallWidthCm', equals: 750, label: 'three panels across' },
    { path: 'structuredContent.result.wallHeightCm', equals: 400, label: 'two panels up' },
    { path: 'structuredContent.result.primaryNode', equals: 'Node_0', label: 'the first node is primary' },
    { path: 'structuredContent.result.rows', includesObject: { node: 'Node_3', host: '10.0.0.12', window: '1280x720 at 1280,0' }, label: 'the second window on the second host sits beside the first' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
    { path: 'structuredContent.result.actorName', equals: ACTOR, label: 'placed' }] },
  { scenario: 'READ: verify_ndisplay_config reads the asset', toolName: 'manage_sequence', arguments: { action: 'verify_ndisplay_config', assetPath: `${FOLDER}/NDC_Wall` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.nodes', equals: 6, label: 'six nodes' }] },
  { scenario: 'READ: verify_ndisplay_config reads the placed root actor', toolName: 'manage_sequence', arguments: { action: 'verify_ndisplay_config', actorName: ACTOR }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the placed wall is sound too' },
    { path: 'structuredContent.result.config', equals: ACTOR, label: 'read from the actor' }] },
  { scenario: 'CREATE: make_ndisplay_config defaults and a taken name', toolName: 'manage_sequence', arguments: { action: 'make_ndisplay_config', path: FOLDER, name: 'NDC_Wall' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the default wall passes' },
    { path: 'structuredContent.result.panels', equals: 2, label: 'two panels by default' },
    { path: 'structuredContent.result.assetPath', notIncludes: 'NDC_Wall.NDC_Wall', label: 'a new name beside the first wall' }] },
  { scenario: 'Cleanup: the wall actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the configs', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

// nDisplay is an optional engine plugin: a project that has it off (the test project on an engine install without its
// content, whose display-device component needs it at startup) is refused NDISPLAY_PLUGIN_NOT_ENABLED before anything
// is made, and the cases are skipped there.
runToolTests('ndisplay-config', testCases, { absentOn: ['NDISPLAY_NOT_BUILT', 'NDISPLAY_PLUGIN_NOT_ENABLED', 'ENGINE_VERSION_UNSUPPORTED'] });
