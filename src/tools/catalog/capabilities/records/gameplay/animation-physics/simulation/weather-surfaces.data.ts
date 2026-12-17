/**
 * animation_physics weather-on-surfaces records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Weather/): compile_weather_surfaces, audit_weather_surfaces.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'weather_surfaces';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const XYZ = (description: string): JsonObject => ({ type: 'object', properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, additionalProperties: false, description });

const WEATHER_IN: Record<string, JsonObject> = {
  actorNames: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 256, description: 'The actors whose static meshes take the weather, by label or name (default every static mesh in the editor level that blocks visibility traces; instanced meshes are skipped and listed). They only say where the weather is laid: what shelters them is any geometry in the loaded levels that blocks visibility traces, named here or not (a bridge, a roof, foliage, a landscape).' },
  precipitation: { type: 'string', enum: ['snow', 'rain'], description: 'What falls (default snow): snow lies as depth, rain wets as a water film.' },
  rateMmH: { type: 'number', minimum: 0, description: 'Water equivalent an open level gauge catches, mm per hour (default 2 for snow, 5 for rain).' },
  hours: { type: 'number', minimum: 0, description: 'How long it falls, hours (default 2).' },
  windMs: XYZ('Horizontal wind, m/s ({x, y}; z is ignored): it tilts the fall, so lee sides stay clear and windward walls catch some.'),
  fallSpeedMs: { type: 'number', minimum: 0.1, description: 'The flakes\' or drops\' fall speed, m/s (default 1 for snow, 6.5 for rain); with the wind it sets the fall direction.' },
  coneDeg: { type: 'number', minimum: 0, maximum: 60, description: 'Flutter: the half-angle of the cone the fall directions fill, degrees (default 15 for snow, 3 for rain).' },
  snowDensity: { type: 'number', minimum: 20, maximum: 900, description: 'The lying snow\'s density, kg/m^3 (default 100: fresh snow).' },
  reposeDeg: { type: 'number', minimum: 1, maximum: 89, description: 'Snow\'s angle of repose, degrees (default 50): steeper surfaces shed it, and snow surfaces steeper than it level out.' },
  filmMm: { type: 'number', minimum: 0.01, description: 'Rain: the water film a surface holds when fully wet, mm (default 0.5).' },
  dryingMmH: { type: 'number', minimum: 0, description: 'Rain: evaporation, mm per hour (default 0.2): a surface catching less than this stays dry.' },
  siteCm: { type: 'number', minimum: 2, maximum: 1000, description: 'The largest launch site\'s side, cm (default 50; raised to keep within maxSites).' },
  minSiteCm: { type: 'number', minimum: 1, description: 'Refinement stops at this side, cm (default 6; at most siteCm).' },
  rays: { type: 'integer', minimum: 16, maximum: 4096, description: 'Particles that fall onto each sample (default 192).' },
  refine: { type: 'number', minimum: 0.01, maximum: 1, description: 'A site is cut again where its samples\' exposures differ by more than this (default 0.2).' },
  maxSites: { type: 'integer', minimum: 100, maximum: 400000, description: 'The most launch sites (default 40000): the base cut takes about half (siteCm raised by half until its count, made before any site is, keeps within it), refinement the rest (refinement says when it stopped short). Fewer than the surfaces\' triangles is INVALID_ARGUMENT.' },
  budgetSeconds: { type: 'number', minimum: 1, maximum: 3600, description: 'The time the analysis may take, seconds (default 300): the sky test with its refinement, the snow\'s paths and its settling, under one deadline. The analysis holds the editor\'s game thread that long at most: other calls wait. Refinement that runs out of time stops where it is (refinement budgetSeconds); a launch site left untested, or snow left unrouted or unsettled, is WEATHER_TIMEOUT, with nothing laid or written.' },
  points: { type: 'array', items: XYZ('A world point, cm.'), maxItems: 64, description: 'Points to report: the nearest site\'s exposure, catch and snow or wetness.' },
  skyIgnore: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 64, description: 'Actors the sky test passes through, by label or name, as it passes through the sky domes it finds (skyDomes): a mesh over the level that is not shelter but is no sky dome, such as a sky box with simple or double-sided collision, or a sky dome that does not hold every other blocking actor\'s footprint, which would otherwise cover every surface under it (shelter then names it). They are left out of the sky plane and of every particle\'s trace. The keepPlayTest probes fly in the running game, which still has them: their flakes start on the sky plane, which may lie below these actors, and a probe\'s predictedShare counts them where one crosses a flake\'s path. A name no actor in a level the caller may see answers to is ACTOR_NOT_FOUND.' },
};

const WEATHER_OUT: Record<string, JsonObject> = {
  surfaces: ROWS('Per mesh: actor, component, areaM2, meanExposure (area-weighted), coveredPct (area no particle leaves), maxSnowCm or maxWetness.'),
  precipitation: { type: 'string', description: 'snow or rain.' },
  fallDirection: { type: 'array', items: { type: 'number' }, description: 'The unit fall direction, wind included.' },
  sites: { type: 'integer', description: 'Launch sites built.' },
  siteCm: { type: 'number', description: 'The base site side used.' },
  traces: { type: 'integer', description: 'Exposure traces run: each particle traced down, and back up when nothing stopped it on the way down.' },
  skyZ: { type: 'number', description: 'The sky plane the particles fall from, cm: 100 above the highest geometry in any loaded level that blocks visibility traces, laid or not, skyIgnore\'s actors and the sky domes left out, so it lies inside the domes. Left out when that geometry is in a level outside the caller\'s paths (its height is that geometry\'s).' },
  skySetBy: { type: 'string', description: 'The actor whose geometry sets skyZ (the highest); left out with skyZ.' },
  skyDomes: { type: 'array', items: { type: 'string' }, description: 'The sky domes found and passed through, outermost first: each an actor whose footprint holds every other blocking actor\'s, whose top rises above theirs, and whose collision a trace up over their middle meets while the same trace down does not (the inside of a one-sided sky sphere or sky box). Only those in levels the caller may see are named; left out when none is.' },
  shelter: ROWS('What covers the upward area no particle reaches (coveredUpwardPct): over each such site, the first thing a particle falling onto it meets on its way down, or else on its way back up (a ceiling facing down), summed by actor, the largest first, at most 8 named: actor, coveredM2, coveredPct (of the upward area). Geometry in levels outside the caller\'s paths is one row with no name or place: outsidePaths (how many actors), coveredM2, coveredPct.'),
  refinement: { type: 'string', enum: ['complete', 'maxSites', 'budgetSeconds'], description: 'complete when every site that needed cutting finer was cut; else what stopped it: maxSites (the site budget) or budgetSeconds (the time).' },
  budgetSeconds: { type: 'number', description: 'The time the analysis was given, seconds.' },
  seconds: { type: 'number', description: 'The time the analysis took, seconds.' },
  coveredUpwardPct: { type: 'number', description: 'Of the upward-facing area, the percent fully covered (exposure 0): it gets no snow and stays dry.' },
  snow: OBJ('Snow: fallenM3 (laid before stability), slidM3 (moved by stability), lostM3 (fell off onto nothing laid), openDepthCm (what open level ground gets).'),
  skipped: { type: 'array', items: { type: 'string' }, description: 'Meshes not laid (no collision against visibility traces, or instanced).' },
  points: ROWS('Per asked point: actor, distanceCm (to the nearest site), exposure, catch, snowCm or wetness.'),
};

const SUMMARY_MODEL = 'Each surface is cut into launch sites (each triangle to siteCm, cut again down to minSiteCm where its corners and middle see different exposure: Fearing\'s refinement), and onto each site particles fall from the sky plane along the flutter cone (wind-tilted, uniform in solid angle), the share that reaches it unblocked its exposure (Fearing 2000, "Computer Modelling of Fallen Snow"), so a covered site gets none. Each particle\'s path is traced both ways, down from the sky plane as it falls and back up from the site, and it reaches the site only when neither trace meets anything: the running game\'s collision meets a one-sided mesh only on its face, so a plane facing up (a roof) stops it on the way down and one facing down (a ceiling, such as an interior kit\'s or a blockout\'s with no roof over it) stops it on the way up, as a solid stops it either way. A sky dome is passed through: an actor whose footprint holds every other blocking actor\'s, whose top rises above theirs, and whose collision a trace up over their middle meets while the same trace down does not, as the inside of a one-sided sky sphere or sky box is (skyDomes names them). The sky plane lies inside the domes, above every loaded level\'s other geometry that blocks visibility traces but the actors in skyIgnore, and anything under it shelters, laid or not: a street laid alone still stays clear under the bridge over it. A mesh over the level that a trace meets from above too (a solid lid, a sky box with simple or double-sided collision), or a dome that does not hold every other blocking actor\'s footprint, is shelter: shelter names it, and skyIgnore leaves it out. One inward-facing shell around all of a level\'s other blocking geometry is taken for a sky dome even when it is a room: give it a roof or double-sided collision and it shelters. Geometry in a level outside the caller\'s paths shelters all the same, since the running game meets it, but no reply names or places it: shelter counts it without a name, and skyZ and skySetBy are left out when it sets the sky plane. A site catches the water of each unblocked direction through its projected area against what an open level gauge catches. Snow: that water at snowDensity; then stability by angle of repose: a site steeper than reposeDeg sheds its snow down the slope to the nearby lower snow surface it drops to most steeply, or else off its edge straight down onto whatever lies under it (snow with nothing under it is lost), and neighbouring snow surfaces steeper than reposeDeg level out. Rain: a water film filled by the catch and emptied by drying, the wetness its fill. The whole analysis runs under one deadline (budgetSeconds): refinement stops when it runs out, and a site it left untested or snow it left unsettled is WEATHER_TIMEOUT. It runs on the editor\'s game thread, so it holds the editor for as long as it runs, up to budgetSeconds (5 minutes by default, an hour at most), and then a trace or two per site more for snow falling off edges and for shelter: other calls wait for it, and are refused EDITOR_BLOCKED once the editor has been held a while.';

export const WEATHER_SURFACE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_weather_surfaces`, action: 'compile_weather_surfaces', family: F,
    topics: ['snow on surfaces', 'snow cover', 'wet surfaces', 'rain wetness', 'snow accumulation', 'weather on level', 'covered areas stay dry', 'snow under roofs', 'puddles wet ground'],
    summary: `Lay snow or rain wetness on a level's static meshes by how much of the precipitation reaches each part of them, and make it visible in the level: each mesh's weather baked into a texture over its lightmap UVs (UV 0 when it has no separate lightmap channel) at about a third of the site size (R snow depth over depthScaleCm, G wetness 0..1, the other channel kept from an earlier bake), and shown by an overlay material on the mesh, a translucent pass over its own materials (snow white and matte where the depth reaches FullCoverCm, wetness a dark glossy film), authored once per UV channel through the material tools with an instance per mesh, saved in weatherFolder (5.0 has no overlay pass, so there the maps and instances are written and overlay reads false). ${SUMMARY_MODEL} With keepPlayTest, probe Actor Blueprints of plain engine nodes are placed on covered and exposed upward patches, each lying wholly on its own surface (checked to its corners and edges, so no flake is aimed past the surface's edge); in the running game each drops random flakes from the sky plane along random cone directions onto random points of its patch, each traced by the game's own line traces down to its point and back up to where it started, as the compile traces its particles, and a Play test is kept that no flake ever reaches a covered patch and each exposed patch gets the share the compile predicts for that same flight, within four standard deviations of the flakes flown. Each mesh's map and look are named by its label, its component and a hash of the component's path (T_Weather_<key>, MI_Weather_<key>), so two meshes never share one; a mesh's overlay material that was another is reported as replacedOverlay (undo puts it back). The probes are labelled <probePrefix>_<n> and planned as a compile's director is: a label another actor answers to (or a probe in a level the caller may not see) is refused, a probe of this prefix that runs another Blueprint is replaced in its own level, and a new one goes in the editor's current level. Everything that can refuse is checked before the first write; the maps, materials and probe Blueprint are then saved (each listed in saved), and the level's changes (the overlays, the probes placed and removed) are one undo step (undo). Refused, nothing written: ACTOR_NOT_FOUND (an actor in actorNames or skyIgnore), NO_SURFACES, INVALID_ARGUMENT (maxSites below the surfaces' triangles), WEATHER_TIMEOUT (budgetSeconds ran out), NO_PROBES, NOT_AN_ACTOR_BLUEPRINT (probeBlueprintPath), BLUEPRINT_IN_USE (the probe Blueprint serves actors that are not this prefix's probes), ACTOR_NAME_TAKEN (a probe's label is another actor's), PATH_NOT_PERMITTED (a map's, material's or the probe Blueprint's path, or the level a probe would be placed in, is outside the caller's paths; or, with keepPlayTest, geometry in a level outside them sets the sky plane, whose height every probe would hold), ENGINE_CONTENT, INVALID_PATH, ASSET_ALREADY_EXISTS (another kind of asset holds a map's, material's or the probe Blueprint's name), PIE_ACTIVE, EDITOR_NOT_READY. Refused after a save, the assets saved listed in saved and the level left as it was: WEATHER_WRITE_FAILED, WEATHER_LOOK_FAILED (or the material tools' own code), SAVE_FAILED (a material or the probe Blueprint written but not saved), CREATE_FAILED, PACKAGE_ERROR, SPAWN_FAILED (a probe could not be placed: the overlays and probes are taken back, and each written row's overlay says whether its mesh shows the look now), and the probe Blueprint's authoring codes (NAME_CONFLICT, VARIABLE_TYPE_CONFLICT, NO_EVENT_GRAPH, BEHAVIOUR_IN_USE, DEFAULT_NOT_APPLIED, BEHAVIOUR_BREAKS_COMPILE, STEP_FAILED or the failing step's own code). After a refusal that follows the probe Blueprint's write (SAVE_FAILED, SPAWN_FAILED), its recipe is put back as it was, so probes placed before run what they ran.`,
    whenToUse: ['Snow should lie, or rain should wet, only where the sky reaches: open ground and roofs, not under shelter, eaves, trees or bridges.', 'A level should be shown after snowfall or rain with a set amount, wind and duration.'],
    whenNotToUse: ['Only checking where it would fall (audit_weather_surfaces).', 'Falling snow or rain particles (build_environment configure_snow_particles, configure_rain_particles).', 'Landscape layers or heightfields (the surfaces here are static meshes).'],
    inputProps: {
      ...WEATHER_IN,
      depthScaleCm: { type: 'number', minimum: 0.1, description: 'Snow depth that fills the R channel, cm (default 50).' },
      weatherFolder: { type: 'string', description: 'Content folder for the maps and materials (default /Game/Weather/<level name>).' },
      probesCovered: { type: 'integer', minimum: 0, maximum: 6, description: 'With keepPlayTest: covered probe patches (default 2).' },
      probesPartial: { type: 'integer', minimum: 0, maximum: 6, description: 'With keepPlayTest: partly exposed probe patches, those nearest half exposed (default 2); one fully open patch is always added.' },
      probeFlakes: { type: 'integer', minimum: 10, maximum: 1000, description: 'With keepPlayTest: flakes each probe drops per tick (default 100).' },
      probeBlueprintPath: { type: 'string', description: 'With keepPlayTest: the probe Actor Blueprint, made when absent. Its class defaults carry this compile\'s flake count, so one that serves any actor but this prefix\'s probes the caller may see is refused (BLUEPRINT_IN_USE). By default the Blueprint this prefix\'s probes already run, when it serves them alone, else one of the prefix\'s own: /Game/Weather/<level name>/BP_<probePrefix>, or BP_<probePrefix>_2, _3 and on when that one serves other actors.' },
      probePrefix: { type: 'string', description: 'With keepPlayTest: the probes\' labels, exactly <prefix>_<n> (default WeatherProbe). A probe of this prefix already placed is reused, or replaced when it runs another Blueprint; this prefix\'s probes beyond those placed are removed, whatever Blueprint they run; no other actor\'s label is matched (RoofProbe_3 is no probe of Probe), and a label another actor answers to is refused (ACTOR_NAME_TAKEN).' },
      ...PLAY_TEST_IN,
    },
    required: [],
    outputProps: {
      ...WEATHER_OUT,
      written: ROWS('Per mesh written: actor, component, map, mapSize, uvChannel, material (its overlay instance), maxSnowCm or maxWetness, overlay (whether the mesh shows it: after SPAWN_FAILED took the level step back, as the mesh does now), replacedOverlay (the overlay material it had before, when another; absent once taken back).'),
      saved: { type: 'array', items: { type: 'string' }, description: 'The assets saved: each map, overlay material, instance and the probe Blueprint. Also on a refusal after the first save, which leaves the level as it was.' },
      weatherFolder: { type: 'string', description: 'Where the maps and materials were saved.' },
      depthScaleCm: { type: 'number', description: 'The depth R = 255 stands for, cm.' },
      probes: ROWS('With keepPlayTest: probe, on (the actor under it), location, covered, halfCm, siteExposure, predictedShare (of the flakes aimed at it that reach it), tolerance.'),
      probeBlueprint: { type: 'string', description: 'With keepPlayTest: the probe Blueprint the probes are instances of.' },
      probeFlakesPerTick: { type: 'integer', description: 'Flakes each probe drops per tick.' },
      undo: OBJ('What editor undo takes back: {undoable, transactionScope}; the level\'s changes (the overlays set, the probes placed and removed) are one step, the saved assets are not in it.'),
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['sites'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_weather_surfaces', precipitation: 'snow', rateMmH: 3, hours: 4, windMs: { x: 2, y: 0 } },
    exampleOutput: { success: true, message: 'Weather written to 12 surfaces over 8400 sites.', sites: 8400 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_weather_surfaces`, action: 'audit_weather_surfaces', family: F,
    topics: ['where snow falls', 'sky exposure', 'sky visibility', 'covered area', 'sheltered from rain', 'snow depth check', 'is this covered'],
    summary: `Work out, changing nothing, where snow or rain reaches a level's static meshes and how much lies there. ${SUMMARY_MODEL} Reports each mesh's exposure and covered share, what covers the surfaces (shelter), the snow volume laid, moved and lost, and the values at the points asked about. Refused: ACTOR_NOT_FOUND (an actor in actorNames or skyIgnore), NO_SURFACES, INVALID_ARGUMENT (maxSites below the surfaces' triangles), WEATHER_TIMEOUT (budgetSeconds ran out), PIE_ACTIVE, EDITOR_NOT_READY.`,
    whenToUse: ['Checking which surfaces are sheltered from snow or rain, or how deep snow would lie, before writing it.'],
    whenNotToUse: ['Writing it to the meshes (compile_weather_surfaces).'],
    inputProps: WEATHER_IN,
    required: [],
    outputProps: WEATHER_OUT, outputRequired: ['sites'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_weather_surfaces', precipitation: 'rain', points: [{ x: 0, y: 0, z: 0 }] },
    exampleOutput: { success: true, message: 'Weather laid on 12 surfaces over 8400 sites (nothing written).', sites: 8400 },
  }),
];
