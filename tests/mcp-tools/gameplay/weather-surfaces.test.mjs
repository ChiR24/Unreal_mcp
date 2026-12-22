#!/usr/bin/env node
/**
 * audit_weather_surfaces and compile_weather_surfaces on a level built from EngineWire's own tools: a 20 m floor, a
 * 4 m roof slab 3 m up over it, a 1 m box and a 2 m slab tilted 30 degrees, all of the engine's cube. Snow falling
 * straight (2 mm/h of water for 2 h at 100 kg/m^3 lies 4 cm deep on open level ground): the floor under the roof gets
 * none (exposure 0), the open floor, the roof and the box top get the full 4 cm, the 30 degree slab cos 30 of it, and
 * the box's vertical sides shed theirs (steeper than the 50 degree angle of repose). A wind of 0.5 m/s tilts the fall
 * 27 degrees: the windward part under the roof is reached, the leeward part is not. Rain wets the open floor fully and
 * leaves the covered floor dry; a drizzle below the drying rate leaves everything dry. compile bakes it into a map per
 * mesh over its lightmap UVs, shows it with an overlay material made through the material tools, and keeps a Play test whose probes drop random flakes in the running game: none reach the covered
 * patches, and the exposed patches get their predicted share. Powder (50 kg/m^3, 25 degree repose) lies 8 cm and slides
 * off the 30 degree slab; flakes at 0.5 m/s in a 0.5 m/s wind come in at 45 degrees; a drizzle fills 0.8 of a 0.25 mm
 * film; a draft pass keeps to its site budget; a heavy wet snowfall (24 cm on the roof) is written at a 30 cm scale
 * with probes of its own. A low table (a 5 cm top 60 cm up, closer to the floor than the snow's neighbour reach at a
 * 60 cm site size) keeps its 4 cm, and the floor under it stays bare: snow moves only where no solid lies between.
 * Missing actors and Play are refused, and a probe Blueprint that is no actor is refused before anything is written
 * (no map baked). A compile's level changes (the overlays, the probes) are one undo step.
 * Shelter is whatever blocks the traces, laid or not: the floor laid alone stays dry under the roof, and a street laid
 * alone under a bridge deck 5 m up (not laid) gets no snow under it, while its open stretch gets the open 4 cm; a
 * compile of the street alone keeps a Play test whose covered probe under the bridge gets no flake in the running game.
 * Each flake is traced down from the sky plane and back up from the site, as the running game's collision meets a
 * one-sided mesh only on its face: the street stays bare under a one-sided plane facing up (a roof) and under one facing
 * down with nothing over it (a ceiling). The reply names what sets the sky plane and what covers the street (the bridge,
 * then the two planes). A blockout room (a floor, four walls and a one-sided plane ceiling facing down, no roof) keeps
 * its floor bare under snow, the ceiling named for it, and a compile of the floor keeps a Play test whose probes get no
 * flake in the running game. A 200 m lid 20 m up over everything covers every site and is named for it; left out with
 * skyIgnore, the street's own shelter comes back, and a compile of the street that leaves it out keeps a Play test that
 * passes in the running game with the lid still there (the probes' flakes start on the sky plane, under it). A sky
 * sphere 160 m in radius around the whole level, its normals facing in, is found as a sky dome and passed through: the
 * open street gets the open depth under it, the bridge still shelters, and a compile's probes, flying in the running
 * game inside the dome, get what the compile predicts. Lowered until its side comes down to the ground, it is still the
 * sky over a tile just inside its rim, which sees all of it, but the tile's flakes would meet it in the running game,
 * so a compile that keeps a Play test puts no probe there (NO_PROBES).
 * Each probe prefix gets a probe Blueprint of its own: the overnight compile's probes leave the first compile's
 * Blueprint and its Play test as they were (it still passes), and a compile naming the first compile's probe Blueprint
 * for probes of another prefix is refused (BLUEPRINT_IN_USE) before anything is written, as is a compile whose first
 * probe label is a cube's (ACTOR_NAME_TAKEN). The street's probes, recompiled onto a Blueprint the call names, are
 * replaced (three probes still, each running the new Blueprint, and their Play test passes), and a recompile that
 * names none keeps the Blueprint they now run. A one-second budgetSeconds for a sky test of 4096 rays over 2 cm sites
 * runs out (WEATHER_TIMEOUT), with nothing laid.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/WeatherSurfaces_${ts}`;
const FLOOR = `WFloor_${ts}`, ROOF = `WRoof_${ts}`, BOX = `WBox_${ts}`, SLAB = `WSlab_${ts}`, BALL = `WBall_${ts}`, TABLE = `WTable_${ts}`, SHED = `WShed_${ts}`, PORCH = `WPorch_${ts}`;
const STREET = `WStreet_${ts}`, BRIDGE = `WBridge_${ts}`;
// a cube that holds the first label of the probe prefix PROBE_TAKEN, and the Blueprint the street's probes move to
const PROBE_TAKEN = `WProbeN_${ts}`, STREET_PROBES = `${DIR}/BP_StreetProbes`;
// one-sided planes over the street (the engine's Plane faces up), and a lid over the whole test area
const PLANE_UP = `WPlaneUp_${ts}`, PLANE_DOWN = `WPlaneDown_${ts}`, LID = `WLid_${ts}`;
// a blockout room off by itself, its ceiling a one-sided plane facing down with no roof over it
const ROOM_FLOOR = `WRoomFloor_${ts}`, ROOM_CEIL = `WRoomCeiling_${ts}`;
const ROOM_WALLS = ['W', 'E', 'S', 'N'].map(side => `WRoomWall${side}_${ts}`);
// a sky sphere around the whole level, its normals turned in: the geometry tools' sphere, baked with its own triangles
// as its collision, which a trace meets only from inside
const DOME_MESH = `WDomeMesh_${ts}`, DOME = `WDome_${ts}`, RIM_TILE = `WRimTile_${ts}`;
// where each probe prefix's own probe Blueprint goes by default: /Game/Weather/<level name>/BP_<probePrefix>
const PROBE_DIR = `/Game/Weather/WeatherSurfaces_${ts}`;
const ALL = [FLOOR, ROOF, BOX, SLAB];
const Y = 60000;
const ROOM = { x: 2000, y: Y + 2500 }; // the blockout room's middle, off by itself
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const NOT_ACTOR = `${DIR}/BP_NotActor`;
const SAMPLE = { rays: 96, siteCm: 50 };
const AT = {
  underRoof: { x: 0, y: Y, z: 0 }, open: { x: 0, y: Y + 700, z: 0 }, roof: { x: 0, y: Y, z: 310 }, boxTop: { x: 800, y: Y, z: 100 },
  boxSide: { x: 850, y: Y, z: 50 }, slab: { x: -800, y: Y, z: 160 }, windward: { x: -150, y: Y, z: 0 }, leeward: { x: 150, y: Y, z: 0 }, shade45: { x: 300, y: Y, z: 0 },
  underBridge: { x: 0, y: Y - 4000, z: 0 }, openStreet: { x: 1200, y: Y - 4000, z: 0 },
  underPlaneUp: { x: -1000, y: Y - 4000, z: 0 }, underPlaneDown: { x: 600, y: Y - 4000, z: 0 },
};
const SNOW_POINTS = [AT.underRoof, AT.open, AT.roof, AT.boxTop, AT.boxSide, AT.slab];

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `WeatherSurfaces_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a 20 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: FLOOR, location: { x: 0, y: Y, z: -50 }, scale: [20, 20, 1] }, expected: 'success' },
  { scenario: 'Setup: a 4 m roof slab, 3 m up', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: ROOF, location: { x: 0, y: Y, z: 300 }, scale: [4, 4, 0.2] }, expected: 'success' },
  { scenario: 'Setup: a 1 m box', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: BOX, location: { x: 800, y: Y, z: 50 } }, expected: 'success' },
  { scenario: 'Setup: a slab tilted 30 degrees', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: SLAB, location: { x: -800, y: Y, z: 150 }, rotation: { pitch: 30, yaw: 0, roll: 0 }, scale: [2, 2, 0.1] }, expected: 'success' },
  { scenario: 'Setup: saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },

  { scenario: 'AUDIT: snow falling straight', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, points: SNOW_POINTS }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.surfaces`, length: 4, label: 'four surfaces' },
    { path: `${R}.snow.openDepthCm`, approximately: 4, tolerance: 1e-6, label: '4 mm of water at 100 kg/m^3 is 4 cm' },
    { path: `${R}.coveredUpwardPct`, gte: 0.01, label: 'some upward area is covered' },
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the floor under the roof sees no sky' },
    { path: `${R}.points.0.snowCm`, equals: 0, label: 'and gets no snow' },
    { path: `${R}.points.1.exposure`, equals: 1, label: 'the open floor sees all of it' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.01, label: 'and gets the open depth' },
    { path: `${R}.points.2.snowCm`, approximately: 4, tolerance: 0.01, label: 'the roof too' },
    { path: `${R}.points.3.snowCm`, approximately: 4, tolerance: 0.01, label: 'the box top too' },
    { path: `${R}.points.4.snowCm`, equals: 0, label: 'the box side sheds its snow (steeper than the angle of repose)' },
    { path: `${R}.points.5.snowCm`, approximately: 3.4641, tolerance: 0.01, label: 'the 30 degree slab catches cos 30 of it' }] },
  { scenario: 'AUDIT: a wind tilts the fall', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', windMs: { x: 0.5, y: 0 }, ...SAMPLE, points: [AT.windward, AT.leeward] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.fallDirection.0`, approximately: 0.4472, tolerance: 1e-4, label: 'the fall tilted by the wind' },
    { path: `${R}.points.0.exposure`, gte: 0.2, label: 'the windward part under the roof is reached' },
    { path: `${R}.points.1.exposure`, equals: 0, label: 'the leeward part is not' }] },
  { scenario: 'AUDIT: rain wets what it reaches', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE, points: [AT.underRoof, AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, equals: 0, label: 'the covered floor stays dry' },
    { path: `${R}.points.1.wetness`, equals: 1, label: 'the open floor is fully wet' }] },
  { scenario: 'AUDIT: rain on the floor alone: the roof over it is not laid, and the floor under it stays dry all the same', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR], precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE, points: [AT.underRoof, AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.surfaces`, length: 1, label: 'only the floor is laid' },
    { path: `${R}.skyZ`, gte: 410, label: 'the sky lies above the roof, which is not laid' },
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the floor under the roof sees no sky' },
    { path: `${R}.points.0.wetness`, equals: 0, label: 'and stays dry' },
    { path: `${R}.points.1.wetness`, equals: 1, label: 'the open floor is fully wet' }] },
  { scenario: 'AUDIT: a drizzle below the drying rate', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 0.1, hours: 3, ...SAMPLE, points: [AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, equals: 0, label: 'it dries as fast as it falls' }] },
  { scenario: 'Setup: a low table, 60 cm up, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: TABLE, location: { x: 500, y: Y - 600, z: 60 }, scale: [1.8, 0.8, 0.05] }, expected: 'success' },
  { scenario: 'AUDIT: the table top keeps its snow and none pours through it onto the floor under it', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR, TABLE], precipitation: 'snow', rateMmH: 2, hours: 2, rays: 96, siteCm: 60, points: [{ x: 500, y: Y - 600, z: 65 }, { x: 500, y: Y - 600, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.snowCm`, approximately: 4, tolerance: 0.2, label: 'the table top holds the open depth' },
    { path: `${R}.points.1.snowCm`, equals: 0, label: 'the floor under the table stays bare' }] },
  // a shed 6 m long, 3 m deep and 2.6 m tall with a flat 3 x 2 m porch roof on its south side, its top flush with the
  // shed's, read at a coarse 1.4 m site size: the walls' snow drops to their own foot, so the floor under the porch
  // stays as bare as the roof keeps it, never fed by snow drifting in sideways from the walls beside it
  { scenario: 'Setup: a shed, 6 x 3 m and 2.6 m tall, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: SHED, location: { x: -400, y: Y + 600, z: 130 }, scale: [6, 3, 2.6] }, expected: 'success' },
  { scenario: 'Setup: a flat porch roof on its south side, 2.5 m up', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: PORCH, location: { x: -400, y: Y + 350, z: 255 }, scale: [3, 2, 0.1] }, expected: 'success' },
  { scenario: 'AUDIT: on a calm night the walls\' snow falls to their foot and none drifts in under the porch roof', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR, SHED, PORCH], precipitation: 'snow', rateMmH: 2, hours: 2, rays: 96, siteCm: 50, maxSites: 12000, points: [{ x: -400, y: Y + 370, z: 0 }, { x: -400, y: Y - 700, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.snowCm`, lte: 0.5, label: 'the floor under the porch roof stays bare' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.2, label: 'open ground the open depth' }] },
  { scenario: 'Setup: a ball, far off', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: BALL, location: { x: 0, y: Y + 4000, z: 50 } }, expected: 'success' },
  { scenario: 'ERROR: a budget of fewer sites than the ball has triangles', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [BALL], precipitation: 'snow', maxSites: 100 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such actor', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [`Nothing_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'AUDIT: powder (50 kg/m^3, a 25 degree angle of repose) lies twice as deep and slides off the 30 degree slab', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, snowDensity: 50, reposeDeg: 25, ...SAMPLE, points: [AT.open, AT.slab, AT.roof] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.snow.openDepthCm`, approximately: 8, tolerance: 1e-6, label: '4 mm of water at 50 kg/m^3 is 8 cm' },
    { path: `${R}.points.0.snowCm`, approximately: 8, tolerance: 0.02, label: 'the open floor gets the open depth' },
    { path: `${R}.points.1.snowCm`, equals: 0, label: 'the 30 degree slab is steeper than powder\'s repose: it sheds' },
    { path: `${R}.points.2.snowCm`, approximately: 8, tolerance: 0.02, label: 'the flat roof keeps it' }] },
  { scenario: 'AUDIT: flakes falling at 0.5 m/s in a 0.5 m/s wind come in at 45 degrees, within 5 degrees', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', fallSpeedMs: 0.5, windMs: { x: 0.5, y: 0 }, coneDeg: 5, ...SAMPLE, points: [AT.windward, AT.shade45] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.fallDirection.0`, approximately: 0.7071, tolerance: 1e-4, label: 'the fall at 45 degrees' },
    { path: `${R}.points.0.exposure`, gte: 0.99, label: 'the windward part under the roof sees the whole tilted sky' },
    { path: `${R}.points.1.exposure`, equals: 0, label: 'the floor the roof shades from 40 to 50 degrees none of it' }] },
  { scenario: 'AUDIT: sealed paving that holds a 0.25 mm film, a 0.3 mm/h drizzle drying at 0.1 mm/h', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 0.3, hours: 1, filmMm: 0.25, dryingMmH: 0.1, ...SAMPLE, points: [AT.open, AT.underRoof] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, approximately: 0.8, tolerance: 0.01, label: '(0.3 - 0.1) mm over the hour fills 0.8 of the film' },
    { path: `${R}.points.1.wetness`, equals: 0, label: 'the covered paving stays dry' }] },
  { scenario: 'AUDIT: a quick draft pass of at most 600 sites', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, rays: 96, siteCm: 50, maxSites: 600, minSiteCm: 25, refine: 0.5, points: [AT.underRoof, AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.sites`, lte: 600, label: 'within the budget' },
    { path: `${R}.siteCm`, gte: 100, label: 'the spacing widened to fit it' },
    { path: `${R}.points.0.wetness`, equals: 0, label: 'still dry under the roof' },
    { path: `${R}.points.1.wetness`, equals: 1, label: 'and wet in the open' }] },

  // a street laid alone under a bridge deck that is not laid: the deck shelters it all the same
  { scenario: 'Setup: a street 30 m long and 6 m wide, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: STREET, location: { x: 0, y: Y - 4000, z: -10 }, scale: [30, 6, 0.2] }, expected: 'success' },
  { scenario: 'Setup: a bridge deck 4 m wide across it, 5 m up', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: BRIDGE, location: { x: 0, y: Y - 4000, z: 515 }, scale: [4, 10, 0.3] }, expected: 'success' },
  { scenario: 'Setup: a one-sided plane facing up, a roof 3 m up over the street\'s west end', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: PLANE_UP, location: { x: -1000, y: Y - 4000, z: 300 }, scale: [3, 3, 1] }, expected: 'success' },
  { scenario: 'Setup: a one-sided plane facing down, a ceiling 3 m up over the street\'s east part with nothing over it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: PLANE_DOWN, location: { x: 600, y: Y - 4000, z: 300 }, rotation: { pitch: 0, yaw: 0, roll: 180 }, scale: [3, 3, 1] }, expected: 'success' },
  { scenario: 'AUDIT: snow on the street alone, within a 120 s budget: none under the bridge, which is not laid, nor under either plane, and the open depth beside them', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, budgetSeconds: 120, points: [AT.underBridge, AT.openStreet, AT.underPlaneUp, AT.underPlaneDown] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.skySetBy`, equals: BRIDGE, label: 'the bridge deck sets the sky plane' },
    { path: `${R}.shelter.0.actor`, equals: BRIDGE, label: 'and covers the most street' },
    { path: `${R}.shelter`, includesObject: { actor: PLANE_UP }, label: 'then the plane roof' },
    { path: `${R}.shelter`, includesObject: { actor: PLANE_DOWN }, label: 'and the plane ceiling' },
    { path: `${R}.skyDomes`, exists: false, label: 'no sky dome: nothing holds the whole level' },
    { path: `${R}.points.2.snowCm`, equals: 0, label: 'a plane facing up stops the falling snow on its way down: none under it' },
    { path: `${R}.points.3.exposure`, equals: 0, label: 'a plane facing down with nothing over it stops each flake traced back up from the street' },
    { path: `${R}.points.3.snowCm`, equals: 0, label: 'none under it either' },
    { path: `${R}.surfaces`, length: 1, label: 'only the street is laid' },
    { path: `${R}.skyZ`, gte: 629, label: 'the sky lies above the bridge deck (its top 530 cm up)' },
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the street under the bridge sees no sky' },
    { path: `${R}.points.0.snowCm`, equals: 0, label: 'and gets no snow' },
    { path: `${R}.points.1.exposure`, equals: 1, label: 'the open street sees all of it' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.02, label: 'and gets the open depth' },
    { path: `${R}.budgetSeconds`, equals: 120, label: 'the budget asked for' },
    { path: `${R}.refinement`, notIncludes: 'budgetSeconds', label: 'refinement was not cut short by the time' },
    { path: `${R}.seconds`, gte: 0, label: 'the time it took' }] },
  { scenario: 'Cleanup: the plane facing up', toolName: 'control_actor', arguments: { action: 'delete', actorName: PLANE_UP }, expected: 'success' },
  { scenario: 'Cleanup: the plane facing down', toolName: 'control_actor', arguments: { action: 'delete', actorName: PLANE_DOWN }, expected: 'success' },

  // a blockout room, 4 m square and 3 m tall, under snow: walls of the engine's cube and a ceiling of its one-sided
  // plane rolled over to face down, with no roof mesh over it
  { scenario: 'Setup: the room\'s floor, 4 m square, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: ROOM_FLOOR, location: { x: ROOM.x, y: ROOM.y, z: -10 }, scale: [4, 4, 0.2] }, expected: 'success' },
  ...[[-190, 0, 0.2, 4], [190, 0, 0.2, 4], [0, -190, 4, 0.2], [0, 190, 4, 0.2]].map(([dx, dy, sx, sy], i) => ({ scenario: `Setup: the room's wall ${i + 1}, 3 m tall`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: ROOM_WALLS[i], location: { x: ROOM.x + dx, y: ROOM.y + dy, z: 150 }, scale: [sx, sy, 3] }, expected: 'success' })),
  { scenario: 'Setup: the room\'s ceiling, a one-sided plane facing down on the walls, no roof over it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: ROOM_CEIL, location: { x: ROOM.x, y: ROOM.y, z: 300 }, rotation: { pitch: 0, yaw: 0, roll: 180 }, scale: [4, 4, 1] }, expected: 'success' },
  { scenario: 'AUDIT: snow on the room\'s floor: none inside, and the ceiling named for it', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [ROOM_FLOOR], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, points: [{ x: ROOM.x, y: ROOM.y, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the floor inside sees no sky' },
    { path: `${R}.points.0.snowCm`, equals: 0, label: 'and gets no snow' },
    { path: `${R}.coveredUpwardPct`, gte: 99, label: 'all of the floor is covered' },
    { path: `${R}.shelter.0.actor`, equals: ROOM_CEIL, label: 'the ceiling covers the most of it' },
    { path: `${R}.shelter.0.coveredPct`, gte: 70, label: 'all of it inside the walls (the walls cover their own feet)' }] },
  { scenario: 'COMPILE: the room\'s floor, with a Play test of two covered probes', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [ROOM_FLOOR], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Room`, keepPlayTest: true, probePrefix: `WProbeR_${ts}`, probesCovered: 2, probesPartial: 0 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'roomTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written.0.maxSnowCm`, equals: 0, label: 'no snow anywhere on the floor' },
    { path: `${R}.probes`, length: 2, label: 'two covered probes, and no open patch for a third' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch' },
    { path: `${R}.probes.0.predictedShare`, equals: 0, label: 'that no flake reaches, traced back up' },
    { path: `${R}.playTest.expect`, length: 2, label: 'one assertion per probe' }] },
  { scenario: 'RUN: in the running game no flake reaches the room\'s floor: each is traced back up into the ceiling', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:roomTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Cleanup: the room\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:roomTest}' }, expected: 'success|not found' },
  ...[0, 1].map(i => ({ scenario: `Cleanup: room probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeR_${ts}_${i}` }, expected: 'success|not found' })),
  ...[ROOM_FLOOR, ...ROOM_WALLS, ROOM_CEIL].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success' })),
  { scenario: 'Setup: a 200 m lid 20 m up over the whole test area', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: LID, location: { x: 0, y: Y, z: 2000 }, scale: [200, 200, 0.1] }, expected: 'success' },
  { scenario: 'AUDIT: under the lid no snow reaches the street anywhere, and the reply says what covers it', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [STREET], precipitation: 'snow', ...SAMPLE, points: [AT.openStreet] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the open street is covered' },
    { path: `${R}.coveredUpwardPct`, equals: 100, label: 'all of it' },
    { path: `${R}.skySetBy`, equals: LID, label: 'the lid sets the sky plane' },
    { path: `${R}.shelter.0.actor`, equals: LID, label: 'and is what covers the street' },
    { path: `${R}.shelter.0.coveredPct`, gte: 99.9, label: 'all of it' }] },
  { scenario: 'AUDIT: the lid left out of the sky test: the street\'s own shelter comes back', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, skyIgnore: [LID], points: [AT.underBridge, AT.openStreet] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.skySetBy`, equals: BRIDGE, label: 'the bridge deck sets the sky plane again' },
    { path: `${R}.skyZ`, gte: 629, label: 'just above it' },
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the street under the bridge sees no sky' },
    { path: `${R}.points.1.exposure`, equals: 1, label: 'the open street sees all of it' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.02, label: 'and gets the open depth' }] },
  { scenario: 'COMPILE: the street under the lid, the lid left out, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, skyIgnore: [LID], weatherFolder: `${DIR}/Lidded`, keepPlayTest: true, probePrefix: `WProbeL_${ts}`, probesCovered: 1, probesPartial: 1 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'liddedTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written.0.maxSnowCm`, approximately: 4, tolerance: 0.05, label: 'the open street carries the open depth' },
    { path: `${R}.probes`, length: 3, label: 'one covered, one partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch, under the bridge' },
    { path: `${R}.probes.2.predictedShare`, gte: 0.95, label: 'the open patch gets nearly every flake: they start under the lid' }] },
  { scenario: 'RUN: in the running game, with the lid still there, the street\'s probes get what the compile predicts', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:liddedTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: a skyIgnore actor that does not exist', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [STREET], skyIgnore: [`Nothing_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the lid', toolName: 'control_actor', arguments: { action: 'delete', actorName: LID }, expected: 'success' },

  // a sky sphere 160 m in radius around the whole level, its normals turned in
  { scenario: 'Setup: a sphere 160 m in radius round the level', toolName: 'manage_geometry', arguments: { action: 'create_sphere', name: DOME_MESH, radius: 16000, location: { x: 0, y: Y, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: turned inside out, so it faces in as a sky dome does', toolName: 'manage_geometry', arguments: { action: 'flip_normals', actorName: DOME_MESH }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: baked to a static mesh whose collision is its own one-sided triangles', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: DOME_MESH, outputPath: `${DIR}/SM_SkyDome`, collision: 'complex' }, expected: 'success' },
  { scenario: 'Setup: the sky dome placed round the level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: `${DIR}/SM_SkyDome`, actorName: DOME, location: { x: 0, y: Y, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: the sphere it was baked from taken away', toolName: 'control_actor', arguments: { action: 'delete', actorName: DOME_MESH }, expected: 'success' },
  { scenario: 'AUDIT: inside the sky dome the open street still gets the open depth, and the bridge still shelters', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, points: [AT.openStreet, AT.underBridge] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.skyDomes`, includes: DOME, label: 'the sphere is found as a sky dome' },
    { path: `${R}.skySetBy`, equals: BRIDGE, label: 'the bridge deck sets the sky plane, inside the dome' },
    { path: `${R}.skyZ`, lte: 1000, label: 'far under the dome\'s top' },
    { path: `${R}.points.0.exposure`, equals: 1, label: 'the open street sees all of the sky' },
    { path: `${R}.points.0.snowCm`, approximately: 4, tolerance: 0.02, label: 'and gets the open depth' },
    { path: `${R}.points.1.exposure`, equals: 0, label: 'the street under the bridge sees none' },
    { path: `${R}.shelter.0.actor`, equals: BRIDGE, label: 'the bridge covers the street' },
    { path: `${R}.shelter`, notIncludesObject: { actor: DOME }, label: 'the dome covers none of it' }] },
  { scenario: 'COMPILE: the street inside the sky dome, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Domed`, keepPlayTest: true, probePrefix: `WProbeD_${ts}`, probesCovered: 1, probesPartial: 1 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'domedTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written.0.maxSnowCm`, approximately: 4, tolerance: 0.05, label: 'the open street carries the open depth' },
    { path: `${R}.probes`, length: 3, label: 'one covered, one partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch, under the bridge' },
    { path: `${R}.probes.2.predictedShare`, gte: 0.95, label: 'the open patch gets nearly every flake: they fly inside the dome' }] },
  { scenario: 'RUN: in the running game, inside the sky dome, the street\'s probes get what the compile predicts', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:domedTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Cleanup: the domed street\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:domedTest}' }, expected: 'success|not found' },
  ...[0, 1, 2].map(i => ({ scenario: `Cleanup: domed street probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeD_${ts}_${i}` }, expected: 'success|not found' })),
  { scenario: 'AUDIT: the sky dome laid alone: the sky plane still lies over the street\'s bridge, inside it', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [DOME], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.skyDomes`, includes: DOME, label: 'found as a sky dome' },
    { path: `${R}.skySetBy`, equals: BRIDGE, label: 'the bridge deck sets the sky plane' },
    { path: `${R}.skyZ`, lte: 1000, label: 'not the dome\'s own top' }] },
  { scenario: 'Setup: the dome lowered 80 m, so that its side comes down to the ground 138 m out', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: DOME, location: { x: 0, y: Y, z: -8000 } }, expected: 'success' },
  { scenario: 'Setup: a tile 1 m square just inside its rim', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: RIM_TILE, location: { x: 13500, y: Y, z: -10 }, scale: [1, 1, 0.2] }, expected: 'success' },
  { scenario: 'AUDIT: near the rim the dome is still the sky', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [RIM_TILE], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, points: [{ x: 13500, y: Y, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.skyDomes`, includes: DOME, label: 'the lowered sphere is a sky dome all the same' },
    { path: `${R}.points.0.exposure`, equals: 1, label: 'the tile sees all of the sky' }] },
  { scenario: 'ERROR: a Play test of the tile alone: its flakes would meet the dome in the running game, so no probe is put there', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [RIM_TILE], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Rim`, keepPlayTest: true, probePrefix: `WProbeE_${ts}` }, expected: 'error|NO_PROBES', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'the rim of a sky dome', label: 'saying why' }] },
  { scenario: 'Cleanup: the tile', toolName: 'control_actor', arguments: { action: 'delete', actorName: RIM_TILE }, expected: 'success' },
  { scenario: 'Cleanup: the sky dome', toolName: 'control_actor', arguments: { action: 'delete', actorName: DOME }, expected: 'success' },
  { scenario: 'ERROR: a one-second budget for 4096 rays a sample over 2 cm sites runs out, and nothing is laid', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR], precipitation: 'snow', rays: 4096, siteCm: 2, minSiteCm: 1, maxSites: 400000, budgetSeconds: 1 }, expected: 'error|WEATHER_TIMEOUT', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'budgetSeconds', label: 'names the limit' }] },

  { scenario: 'Setup: an interface that is no actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: NOT_ACTOR, blueprintType: 'Interface' }, expected: 'success' },
  { scenario: 'ERROR: a probe Blueprint that is no actor, refused before any write', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', ...SAMPLE, weatherFolder: `${DIR}/Refused`, keepPlayTest: true, probeBlueprintPath: NOT_ACTOR }, expected: 'error|NOT_AN_ACTOR_BLUEPRINT', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'nothing was written', label: 'says so' }] },
  { scenario: 'VERIFY: the refused compile baked no map and made no look', toolName: 'manage_asset', arguments: { action: 'list', path: DIR, recursive: true, filter: '_Weather_' }, expected: 'success', assertions: [
    { path: `${R}.assets`, notIncludesObject: { packagePath: `${DIR}/Refused` }, label: 'no T_Weather_ map, no MI_Weather_ look in its folder' },
    { path: `${R}.totalCount`, equals: 6, label: 'only the room\'s, the lidded street\'s and the domed street\'s maps and looks' }] },
  { scenario: 'COMPILE: snow written to the meshes, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Weather`, keepPlayTest: true, probePrefix: `WProbe_${ts}` }, expected: 'success', timeoutMs: 600000, captureResult: [{ key: 'probeTest', fromField: 'result.playTest.id' }, { key: 'probeBp', fromField: 'result.probeBlueprint' }], assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh written' },
    { path: `${R}.probeBlueprint`, includes: `${PROBE_DIR}/BP_WProbe_${ts}`, label: 'the probes\' own Blueprint, beside the level\'s weather' },
    { path: `${R}.saved`, includes: `${PROBE_DIR}/BP_WProbe_${ts}`, label: 'listed among the assets saved' },
    { path: `${R}.written.1.maxSnowCm`, approximately: 4, tolerance: 0.05, label: 'the roof carries the open depth' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'the floor shows it' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the overlays and probes are one undo step' },
    { path: `${R}.written.0.uvChannel`, equals: 1, label: 'over the lightmap UVs' },
    { path: `${R}.written.0.material`, includes: 'MI_Weather_', label: 'its own instance' },
    { path: `${R}.written.0.map`, includes: `T_Weather_${FLOOR}_StaticMeshComponent0_`, label: 'a map named by the mesh and its own key' },
    { path: `${R}.depthScaleCm`, equals: 50, label: 'R stands for 50 cm' },
    { path: `${R}.probes`, length: 5, label: 'two covered, two partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch' },
    { path: `${R}.probes.0.predictedShare`, equals: 0, label: 'that no flake reaches' },
    { path: `${R}.probes.4.predictedShare`, gte: 0.95, label: 'the open patch gets nearly every flake' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' },
    { path: `${R}.playTest.expect`, length: 5, label: 'one assertion per probe' }] },
  { scenario: 'RUN: in the running game, no flake reaches a covered patch and the exposed ones get their share', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:probeTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: probes of another prefix on the first compile\'s probe Blueprint, whose class defaults are that compile\'s, refused before any write', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', ...SAMPLE, weatherFolder: `${DIR}/InUse`, keepPlayTest: true, probeBlueprintPath: '${captured:probeBp}', probePrefix: `WProbeX_${ts}` }, expected: 'error|BLUEPRINT_IN_USE', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'nothing was written', label: 'says so' }] },
  { scenario: 'VERIFY: the refused compile wrote nothing in its folder', toolName: 'manage_asset', arguments: { action: 'list', path: DIR, recursive: true, filter: 'InUse' }, expected: 'success', assertions: [
    { path: `${R}.totalCount`, equals: 0, label: 'no asset' },
    { path: `${R}.folderCount`, equals: 0, label: 'not even its folder' }] },
  { scenario: 'Setup: a cube holding the first label of another probe prefix', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: `${PROBE_TAKEN}_0`, location: { x: 3000, y: Y, z: 50 } }, expected: 'success' },
  { scenario: 'ERROR: probes whose first label is the cube\'s, refused before any write', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', ...SAMPLE, weatherFolder: `${DIR}/Taken`, keepPlayTest: true, probePrefix: PROBE_TAKEN }, expected: 'error|ACTOR_NAME_TAKEN', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'nothing was written', label: 'says so' },
    { path: 'structuredContent.message', includes: 'probePrefix', label: 'and which input to change' }] },
  { scenario: 'VERIFY: the refused compile made no probe Blueprint', toolName: 'manage_asset', arguments: { action: 'list', path: PROBE_DIR, recursive: true, filter: PROBE_TAKEN }, expected: 'success', assertions: [
    { path: `${R}.totalCount`, equals: 0, label: 'no BP_WProbeN_ Blueprint' }] },
  { scenario: 'COMPILE: a heavy wet snowfall overnight, written at a 30 cm scale, with one covered and three partly exposed probes', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 6, hours: 12, snowDensity: 300, reposeDeg: 45, fallSpeedMs: 1.5, coneDeg: 10, depthScaleCm: 30, rays: 96, siteCm: 50, maxSites: 20000, minSiteCm: 10, refine: 0.25, weatherFolder: `${DIR}/Weather`, keepPlayTest: true, probePrefix: `WProbeH_${ts}`, probesCovered: 1, probesPartial: 3, probeFlakes: 200 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'heavyTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.probeBlueprint`, includes: `${PROBE_DIR}/BP_WProbeH_${ts}`, label: 'a probe Blueprint of its own, the first compile\'s left as it was' },
    { path: `${R}.written.1.maxSnowCm`, approximately: 24, tolerance: 0.3, label: '72 mm of water at 300 kg/m^3 lies 24 cm on the roof' },
    { path: `${R}.depthScaleCm`, equals: 30, label: 'R stands for 30 cm' },
    { path: `${R}.probes`, length: 5, label: 'one covered, three partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'the covered one first' },
    { path: `${R}.probes.1.covered`, equals: false, label: 'then the partly exposed' },
    { path: `${R}.probeFlakesPerTick`, equals: 200, label: '200 flakes a tick each' },
    { path: `${R}.playTest.expect`, length: 5, label: 'one assertion per probe' }] },
  { scenario: 'RUN: the overnight snowfall\'s probes in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:heavyTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'RUN: the first compile\'s Play test still passes after the overnight compile wrote probes of its own', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:probeTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: the street alone, with a Play test whose covered probe lies under the bridge', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Street`, keepPlayTest: true, probePrefix: `WProbeS_${ts}`, probesCovered: 1, probesPartial: 1, budgetSeconds: 300 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'streetTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written`, length: 1, label: 'the street written' },
    { path: `${R}.budgetSeconds`, equals: 300, label: 'within the budget asked for' },
    { path: `${R}.probes`, length: 3, label: 'one covered, one partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch, under the bridge' },
    { path: `${R}.probes.0.predictedShare`, equals: 0, label: 'that no flake reaches' },
    { path: `${R}.probes.2.predictedShare`, gte: 0.95, label: 'the open patch gets nearly every flake' }] },
  { scenario: 'RUN: in the running game no flake reaches the street under the bridge, and the open street gets its share', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:streetTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: the street\'s probes moved onto a Blueprint the call names: each is replaced', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Street`, keepPlayTest: true, probePrefix: `WProbeS_${ts}`, probesCovered: 1, probesPartial: 1, probeBlueprintPath: STREET_PROBES }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'movedTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.probeBlueprint`, includes: STREET_PROBES, label: 'the Blueprint named' },
    { path: `${R}.probes`, length: 3, label: 'three probes' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the replacement is one undo step' }] },
  { scenario: 'VERIFY: three street probes still, not six', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `WProbeS_${ts}_` }, expected: 'success', assertions: [
    { path: `${R}.count`, equals: 3, label: 'each old probe was taken away' }] },
  { scenario: 'VERIFY: the first street probe runs the Blueprint named', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `WProbeS_${ts}_0` }, expected: 'success', assertions: [
    { path: `${R}.actors`, length: 1, label: 'one probe answers to the label' },
    { path: `${R}.actors.0.class`, includes: 'BP_StreetProbes', label: 'its class' }] },
  { scenario: 'RUN: the replaced street probes in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:movedTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: the street again, naming no probe Blueprint: its probes keep the one they run', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: [STREET], precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Street`, keepPlayTest: true, probePrefix: `WProbeS_${ts}`, probesCovered: 1, probesPartial: 1 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'keptTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.probeBlueprint`, includes: STREET_PROBES, label: 'the Blueprint they run, which serves them alone' },
    { path: `${R}.probes`, length: 3, label: 'three probes' }] },
  { scenario: 'COMPILE: rain into the same maps and materials, on stone holding a 1 mm film and drying at 0.5 mm/h', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, filmMm: 1, dryingMmH: 0.5, ...SAMPLE, weatherFolder: `${DIR}/Weather` }, options: { maxReplyChars: 30000 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh rewritten' },
    { path: `${R}.written.0.maxWetness`, equals: 1, label: 'the open floor is wet' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'still shown' },
    { path: `${R}.weatherFolder`, equals: `${DIR}/Weather`, label: 'in the folder named' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:probeTest}' }, expected: 'success|not found' },
  ...[0, 1, 2, 3, 4].map(i => ({ scenario: `Cleanup: probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbe_${ts}_${i}` }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the overnight test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:heavyTest}' }, expected: 'success|not found' },
  ...[0, 1, 2, 3, 4].map(i => ({ scenario: `Cleanup: overnight probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeH_${ts}_${i}` }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the street\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:streetTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the lidded street\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:liddedTest}' }, expected: 'success|not found' },
  ...[0, 1, 2].map(i => ({ scenario: `Cleanup: lidded street probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeL_${ts}_${i}` }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the replaced street probes\' test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:movedTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the kept street probes\' test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:keptTest}' }, expected: 'success|not found' },
  ...[0, 1, 2].map(i => ({ scenario: `Cleanup: street probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeS_${ts}_${i}` }, expected: 'success|not found' })),
  ...[...ALL, BALL, TABLE, SHED, PORCH, STREET, BRIDGE, `${PROBE_TAKEN}_0`, PLANE_UP, PLANE_DOWN, LID, ROOM_FLOOR, ...ROOM_WALLS, ROOM_CEIL, DOME_MESH, DOME, RIM_TILE].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the probe Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', path: PROBE_DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('weather-surfaces', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
