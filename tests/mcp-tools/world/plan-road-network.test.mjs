#!/usr/bin/env node
// build_environment plan_road_network: five sites on a flat landscape are joined by the shortest network of drivable
// roads, proved within grade and connected; a sixth site off the landscape (no ground under it) is refused as a road
// and left apart while the other five stay joined; too few sites and an unknown ground actor are refused.
// (tests/mcp-tools/world/plan-road-network.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const LANDSCAPE = `NetworkLandscape_${ts}`;
const at = { x: 1100000, y: 600000, z: 0 };
// 4 x 4 components of 63 quads: 252 m a side. Four sites at a 120 m square's corners and one at its centre.
const site = (x, y) => ({ x: at.x + x * 100, y: at.y + y * 100 });
const sites = [site(60, 60), site(180, 60), site(180, 180), site(60, 180), site(120, 120)];

const testCases = [
  { scenario: 'Setup: a landscape', toolName: 'build_environment', arguments: { action: 'create_landscape', name: LANDSCAPE, location: at, componentCount: { x: 4, y: 4 }, quadsPerSection: 63, sectionsPerComponent: 1 }, expected: 'success' },
  { scenario: 'PLAN: five sites joined by four roads', toolName: 'build_environment', arguments: { action: 'plan_road_network', sites, maxGradePercent: 10, width: 500 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'joined, within grade' },
    { path: 'structuredContent.result.roads', minLength: 4, label: 'four roads' },
    { path: 'structuredContent.result.totalLengthM', approximately: 339.4, tolerance: 15, label: 'the tree through the centre (4 x 84.9 m)' },
    { path: 'structuredContent.result.nextCalls.0.action', equals: 'create_road_spline', label: 'ready to lay' },
    { path: 'structuredContent.result.stopped', equals: false, label: 'settled in time' },
  ] },
  { scenario: 'PLAN: each site offered only its nearest, the corners still joined through the centre', toolName: 'build_environment', arguments: { action: 'plan_road_network', sites, maxGradePercent: 10, width: 500, candidates: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.connected', equals: true, label: 'joined' },
    { path: 'structuredContent.result.roadsSearched', lte: 4, label: 'no road searched past the four to the centre' },
    { path: 'structuredContent.result.totalLengthM', approximately: 339.4, tolerance: 15, label: 'the same tree' },
  ] },
  { scenario: 'PLAN: a site off the landscape is left apart', toolName: 'build_environment', arguments: { action: 'plan_road_network', sites: [...sites, site(320, 120)], maxGradePercent: 10, width: 500 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.connected', equals: false, label: 'not connected' },
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'inconclusive' },
    { path: 'structuredContent.result.groups', minLength: 2, label: 'two groups' },
    { path: 'structuredContent.result.roads', minLength: 4, label: 'the five still joined' },
    { path: 'structuredContent.result.refused.0.code', equals: 'POINT_BLOCKED', label: 'no ground under it' },
  ] },
  { scenario: 'ERROR: one site (the schema refuses it)', toolName: 'build_environment', arguments: { action: 'plan_road_network', sites: [sites[0]] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: no such ground actor', toolName: 'build_environment', arguments: { action: 'plan_road_network', sites, groundActors: [`NoGround_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the landscape', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [LANDSCAPE] }, expected: 'success' },
];

runToolTests('plan-road-network', testCases, {});
