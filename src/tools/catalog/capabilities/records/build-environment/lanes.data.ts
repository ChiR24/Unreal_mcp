/**
 * Lane graph, traffic, lane agent and streaming records (6 actions): verify_lane_graph, build_lane_graph and simulate_traffic,
 * answered by the EngineWireZoneGraph bridge plugin (plugins/EngineWireZoneGraph/Source/EngineWireZoneGraph/Private/Lanes/),
 * populate_lanes and verify_lane_agents, by the same pack's Mass agents (Private/Agents/), and
 * predict_streaming, answered by the EngineWireWorld pack (plugins/EngineWire/Source/EngineWireWorld/Private/Streaming/).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildRecord, INSTANCED_USAGE_OUT } from './helpers.js';
import { int, num } from '../shared/schema-props.js';

const F = 'lanes';
const ZONEGRAPH = ['ZoneGraph'] as const;
const MASS = ['ZoneGraph', 'MassCrowd'] as const;
const OBJ = (description: string) => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const ROWS = (description: string) => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const AGENT = {
  agentWidthCm: { type: 'number', minimum: 1, maximum: 10000, description: 'The agent\'s width in cm: a lane narrower is reported (default 180).' },
  turnRadiusCm: { type: 'number', minimum: 0, maximum: 100000, description: 'The agent\'s tightest turn in cm: a tighter bend is reported (default 0: any).' },
  checkGround: { type: 'boolean', description: 'Trace the ground under each lane and sweep the agent along it (default true).' },
};
const PROBLEMS = ROWS('Each finding: check, count, text, at (rows of {at [x, y, z], lane, and widthCm, radiusCm or by}, or names for stale).');

export const LANE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.verify_lane_graph', action: 'verify_lane_graph', family: F,
    topics: ['zone graph', 'zonegraph lanes', 'traffic lanes', 'lane graph', 'dead end lanes', 'mass traffic lanes', 'crowd lanes', 'road lanes check'],
    whenToUse: ['After placing or editing Zone Shapes (or roads), before running Mass crowds or traffic on them: find lanes that lead nowhere, cannot be reached, are too narrow or tight, float or run into walls.'],
    whenNotToUse: ['Lanes should be made from road splines (build_lane_graph).', 'Traffic should be run on them (simulate_traffic).'],
    summary: 'Judge the level\'s built ZoneGraph lanes for an agent (a car, a walker), changing nothing. The lanes of every ZoneGraph Data actor are read as one graph. Problems: stale (Zone Shapes or the build settings changed since the lanes were built: the hash each data actor was built from, made again from the shapes as they are), dead_end (a lane with no lane after it), cut_off (lanes outside the largest strongly connected part: an agent there cannot get back to the rest, or none can get there), narrow (narrower than agentWidthCm), sharp_turn (a bend tighter than turnRadiusCm, measured as the circle through points a quarter of the radius apart), off_ground (no ground within 150 cm under a lane) and blocked (the agent\'s box, its bottom 40 cm over the lane, swept along it meets a wall or a prop: by names it). In Play it judges the lanes the running level carries (what Mass agents use; stale is not checked there), else the editor\'s level (world says which). Each check lists up to 50 places with the lane index. conflicts counts pairs of intersection lanes that cross or merge. Refused with NO_LANE_GRAPH (no lanes and no shapes), ZONEGRAPH_PLUGIN_NOT_ENABLED, ZONEGRAPH_NOT_BUILT (EngineWire\'s ZoneGraph bridge plugin, EngineWireZoneGraph, is off: enable_plugin ZoneGraph turns it on).',
    inputProps: { ...AGENT,
      agentHeightCm: { type: 'number', minimum: 1, maximum: 10000, description: 'The agent\'s height in cm for the sweep (default 160).' } },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: nothing found.' },
      problems: PROBLEMS,
      lanes: int('Lanes.'), zones: int('Zones (one per shape).'), lengthM: num('Lane length in all, in m.'),
      parts: int('Strongly connected parts.'), conflicts: int('Pairs of intersection lanes that cross or merge.'),
      world: { type: 'string', enum: ['editor', 'play'], description: 'Which level was judged.' },
    },
    plugins: ZONEGRAPH, effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'verify_lane_graph', agentWidthCm: 200, turnRadiusCm: 600 },
    exampleOutput: { success: true, message: '48 lanes (2310 m) in 1 parts; no problems.', verdict: 'ok' },
  }),
  buildRecord({
    id: 'build_environment.build_lane_graph', action: 'build_lane_graph', family: F,
    topics: ['zone graph from roads', 'make traffic lanes', 'road network lanes', 'zone shapes from splines', 'intersections', 'mass traffic setup'],
    whenToUse: ['Road splines are laid out and need ZoneGraph lanes with working intersections for Mass traffic or crowds.'],
    whenNotToUse: ['The lanes exist and should be checked (verify_lane_graph).'],
    summary: 'Make ZoneGraph lanes from road splines and prove them with verify_lane_graph. Roads (actors with a spline, sampled every 100 cm) are cut where one ends on another within joinCm and where two cross at about one height (300 cm: a bridge is not a crossing); the cuts and road ends within joinCm of each other are one node. Two pieces meeting straight on at one point are joined end to end; any other node with two or more pieces is an intersection: a polygon Zone Shape whose connectors stand where its pieces, cut back to a distance from it of half the road\'s width plus room to turn, end, so the ZoneGraph builder links every lane through it. Each piece is a spline Zone Shape of Bezier points about 6 m apart along the road. The lane profile (lanesEachWay lanes of laneWidthCm each way, or all one way) is added to the project\'s ZoneGraph settings when it has none of that name, written to its DefaultEngine.ini config (laneProfileAdded says so; undo leaves it there). A rerun with the same name replaces the shapes it made (LaneGraph_<name>_, tag McpLaneGraph). ZoneGraph is then built, as its editor button does. One undo step. The reply carries verification: verify_lane_graph\'s verdict. Refused with INVALID_ARGUMENT, ACTOR_NOT_FOUND, NO_SPLINE, ROAD_TOO_SHORT (a stretch between intersections shorter than they take from it), PIE_ACTIVE, ZONEGRAPH_PLUGIN_NOT_ENABLED, ZONEGRAPH_UNAVAILABLE (the world has no ZoneGraph subsystem), ZONEGRAPH_NOT_BUILT (EngineWire\'s ZoneGraph bridge plugin, EngineWireZoneGraph, is off: enable_plugin ZoneGraph turns it on).',
    inputProps: { ...AGENT,
      roads: { type: 'array', items: { type: 'string' }, description: 'Actors whose splines are roads (labels or names).' },
      lanesEachWay: { type: 'integer', minimum: 1, maximum: 8, description: 'Lanes in each direction (default 1).' },
      laneWidthCm: { type: 'number', minimum: 50, maximum: 2000, description: 'Lane width in cm (default 350).' },
      oneWay: { type: 'boolean', description: 'Every lane runs along the spline (default false: half each way).' },
      joinCm: { type: 'number', minimum: 10, maximum: 10000, description: 'How near road ends and roads count as meeting (default the larger of 300 and half the road\'s width).' },
      name: { type: 'string', description: 'Names the shapes made, so a rerun replaces them (default Roads).' } },
    required: ['roads'],
    outputProps: {
      roadShapes: int('Spline Zone Shapes made.'), intersections: int('Polygon Zone Shapes made.'), deadEnds: int('Road ends that meet nothing.'),
      laneProfile: { type: 'string', description: 'The lane profile used.' }, laneProfileAdded: { type: 'boolean', description: 'The profile was new and written to the project\'s ZoneGraph config (DefaultEngine.ini).' }, prefix: { type: 'string', description: 'The label prefix of the shapes made.' },
      verification: OBJ('verify_lane_graph on the result: verdict, problems, lanes, parts, conflicts.'),
    },
    plugins: ZONEGRAPH, effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'build_lane_graph', roads: ['Road_Main', 'Road_Side'], lanesEachWay: 1 },
    exampleOutput: { success: true, message: '3 road shapes and 1 intersections from 2 roads; verify_lane_graph: problems.' },
  }),
  buildRecord({
    id: 'build_environment.simulate_traffic', action: 'simulate_traffic', family: F,
    topics: ['traffic simulation', 'gridlock', 'traffic jam', 'will cars get stuck', 'intersection deadlock', 'mass traffic test', 'car following'],
    whenToUse: ['Before shipping Mass traffic on a road network: will cars flow, jam or lock up, and where.'],
    whenNotToUse: ['The lanes themselves should be checked (verify_lane_graph).'],
    summary: 'Drive cars on the level\'s built ZoneGraph lanes (in Play, the running level\'s) for seconds of simulated time, changing nothing. Cars start spread over the lanes outside intersections (never closer than a car and a 2 m gap), follow the car ahead by the Intelligent Driver Model (Treiber, Hennecke and Helbing 2000: 1.5 m/s2 up, 2.5 m/s2 comfortable braking, 1.5 s headway), slow for bends (a lane\'s limit is the speed whose sideways pull on its tightest bend is 3 m/s2), pick a random next lane at each lane\'s end, and enter an intersection lane only when they have claimed it while no lane that crosses or merges with it holds or has claimed a car. Problems: gridlock (every car stood still for 30 s: the lanes where they stand), jam (lanes where a car stood a minute while others moved), stranded (cars that reached a lane leading nowhere, which leave the run), stale (the lanes are older than their shapes). Refused with NO_LANE_GRAPH, ZONEGRAPH_PLUGIN_NOT_ENABLED, ZONEGRAPH_NOT_BUILT (EngineWire\'s ZoneGraph bridge plugin, EngineWireZoneGraph, is off: enable_plugin ZoneGraph turns it on).',
    inputProps: {
      vehicles: { type: 'integer', minimum: 1, maximum: 5000, description: 'Cars (default 20; fewer when the lanes have no room).' },
      seconds: { type: 'number', minimum: 1, maximum: 7200, description: 'Simulated seconds (default 300), at 10 steps a second.' },
      speedCmS: { type: 'number', minimum: 10, maximum: 20000, description: 'The cars\' desired speed in cm/s (default 1400, about 50 km/h).' },
      carLengthCm: { type: 'number', minimum: 10, maximum: 5000, description: 'Car length in cm (default 450).' },
      seed: { type: 'integer', description: 'Random seed for placement and turns (default 1).' },
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no gridlock, jam or stranded car.' },
      problems: PROBLEMS,
      cars: int('Cars placed.'), simulatedSeconds: num('Seconds simulated.'), meanSpeedCmS: num('Mean speed of all cars over the run.'),
      lanesDriven: int('Lanes some car drove to the end.'), lanes: int('Lanes.'), lanesPerMinute: num('Lane ends reached per minute, by all cars.'),
      gridlockAtSeconds: num('When gridlock set in.'), ms: num('Milliseconds the call took.'),
    },
    plugins: ZONEGRAPH, effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'simulate_traffic', vehicles: 40, seconds: 600 },
    exampleOutput: { success: true, message: '40 cars for 600 s on 48 lanes: mean 1104 cm/s, 48 lanes driven; no problems.', verdict: 'ok' },
  }),
  buildRecord({
    id: 'build_environment.populate_lanes', action: 'populate_lanes', family: F,
    topics: ['mass crowd on lanes', 'mass traffic cars', 'spawn pedestrians on zonegraph', 'mass spawner setup', 'crowd wander state tree', 'cars driving lanes in game', 'populate city'],
    whenToUse: ['The level has built ZoneGraph lanes and the game needs pedestrians or cars that walk or drive them, as Mass entities.'],
    whenNotToUse: ['The lanes are not built yet (build_lane_graph, or Zone Shapes and a ZoneGraph build).', 'Only a traffic forecast is wanted, without agents in the game (simulate_traffic).'],
    summary: 'Make Mass pedestrians or cars that drive the level\'s built ZoneGraph lanes in the game, from the engine\'s runtime classes only, so they run in a packaged build. It makes a Mass StateTree ST_<name> (Wander: ZG Find Wander Target picks a point ahead on the lane, or the next lane at its end, and ZG Path Follow goes there, then again; when no lane leads on, Idle stands 1.5 s and tries again), an entity config DA_<name> (assorted fragments with the agent radius, crowd member, movement at speedCmS, steering, smooth orientation, avoidance, navigation obstacle, ZoneGraph navigation, the StateTree, LOD collector, and crowd visualization drawing the mesh as an instance at every detail level that is drawn, no actor spawned near the viewer; the mesh\'s materials get the instanced static mesh usage, saved, which the editor never sets for agents it draws only in Play), has the engine build the config\'s entity template (a trait missing what it needs refuses), and places (or updates) a Mass Spawner <name>Spawner that spawns count agents on the lanes at Begin Play from a ZoneGraph spawn point generator, one every 2 to 6 agent widths along the lanes. A rerun with the same name rebuilds the assets and the spawner in place. Problems: narrow, sharp_turn and stale from verify_lane_graph judged for the agent\'s width and turn; stranded (a lane end leading nowhere with no lane beside it: a wandering agent at a dead end changes to the lane beside it, so only these strand it) and cut_off (lanes outside the largest part agents can move through, lane changes counted); and over_capacity (more agents asked than the lanes have room for: the generator puts the rest on the same points). Then watch them with verify_lane_agents in Play. Refused with PIE_ACTIVE, INVALID_ARGUMENT, NO_LANE_GRAPH, AGENT_ASSETS_FAILED, AGENT_CONFIG_INVALID (with the engine\'s messages), ZONEGRAPH_PLUGIN_NOT_ENABLED, MASSCROWD_PLUGIN_NOT_ENABLED, ZONEGRAPH_NOT_BUILT (EngineWire\'s ZoneGraph bridge plugin, EngineWireZoneGraph, is off: enable_plugin ZoneGraph turns it on), LANE_AGENTS_NOT_BUILT (the bridge was built without MassCrowd), UNSUPPORTED_VERSION (an engine whose StateTree cannot build lane agents, before 5.5).',
    inputProps: {
      agent: { type: 'string', enum: ['pedestrian', 'car'], description: 'What drives the lanes (default pedestrian: radius 40 cm, 140 cm/s, a cylinder; car: radius 120 cm, 800 cm/s, all at one speed, turn radius 500 cm, a box).' },
      count: { type: 'integer', minimum: 1, maximum: 20000, description: 'Agents spawned at Begin Play (default 40).' },
      radiusCm: { type: 'number', minimum: 5, maximum: 2000, description: 'The agent\'s radius in cm.' },
      speedCmS: { type: 'number', minimum: 10, maximum: 10000, description: 'The agent\'s desired speed in cm/s.' },
      speedVariance: { type: 'number', minimum: 0, maximum: 1, description: 'Share each agent\'s desired speed varies by (default 0.1 for pedestrians, 0 for cars: the engine\'s lane following has no car following, so a faster car drives through a slower one).' },
      turnRadiusCm: { type: 'number', minimum: 0, maximum: 100000, description: 'The agent\'s tightest turn in cm, for the lane check.' },
      mesh: { type: 'string', description: 'Static mesh the agents are drawn with (object path), at its own size with its bottom on the ground (default: the engine cylinder shaped to a walker, or cube to a car).' },
      name: { type: 'string', description: 'Names the assets and spawner (default LanePedestrians or LaneCars).' },
      path: { type: 'string', description: 'Content folder for the assets (default /Game/EngineWire/LaneAgents).' },
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ready', 'problems'], description: 'ready: nothing found that would stop the agents.' },
      problems: PROBLEMS,
      agent: { type: 'string', description: 'pedestrian or car.' }, count: int('Agents the spawner spawns.'), room: int('About how many agents the lanes have room for.'),
      radiusCm: num('Agent radius.'), speedCmS: num('Agent desired speed.'), lanes: int('Lanes.'),
      stateTree: { type: 'string', description: 'The StateTree asset.' }, entityConfig: { type: 'string', description: 'The entity config asset.' },
      spawner: { type: 'string', description: 'The Mass Spawner\'s label.' }, saved: { type: 'boolean', description: 'Both assets saved.' },
      ...INSTANCED_USAGE_OUT,
    },
    plugins: MASS, effect: 'write', latency: 'interactive', resources: 'medium',
    exampleInput: { action: 'populate_lanes', agent: 'car', count: 30 },
    exampleOutput: { success: true, message: '30 car agents on 34 lanes, spawned at Begin Play by LaneCarsSpawner; ready. Watch them in Play with verify_lane_agents.', verdict: 'ready' },
  }),
  buildRecord({
    id: 'build_environment.verify_lane_agents', action: 'verify_lane_agents', family: F,
    topics: ['are mass agents moving', 'mass crowd stuck', 'mass traffic test in play', 'agents off lane', 'zonegraph agents verify', 'crowd overlap'],
    whenToUse: ['In Play, with Mass agents on ZoneGraph lanes (populate_lanes, or a crowd set up by hand): do they move along the lanes, and where do they get stuck, leave their lane or drive through each other.'],
    whenNotToUse: ['The editor is not in Play.', 'A forecast without agents is wanted (simulate_traffic).'],
    summary: 'Watch the Mass agents that have a ZoneGraph lane location in Play for seconds of game time, changing nothing. Every half second each one is sampled: where it is, the point of its lane at its distance along it, and the lane\'s width. The answer comes when the watch ends (the game keeps running); if no agent appears within 5 s it ends at once. Problems: no_agents (none found: no spawner spawned any), no_lane (agents with no lane at the end), off_lane (farther from their lane than half its width, their radius and 50 cm), stuck (stayed within 200 cm, or two of its widths, of one place through the second half of the watch and ended it no farther than that from where it began it: at a lane end leading nowhere, or pushed to and fro in a pile-up; one that kept walking one way is never stuck, however short the watch) and overlap (pairs closer than half their radii summed: a faster one catching a slower one on its lane, or where lanes cross or merge with nothing making one wait: the engine\'s Mass lane following has neither car following nor yielding), each with where. paths gives the first three agents\' positions over the watch. Refused with NOT_PLAYING (also when Play stops before the end), CANCELLED, ZONEGRAPH_PLUGIN_NOT_ENABLED, MASSCROWD_PLUGIN_NOT_ENABLED, ZONEGRAPH_NOT_BUILT (EngineWire\'s ZoneGraph bridge plugin, EngineWireZoneGraph, is off: enable_plugin ZoneGraph turns it on), LANE_AGENTS_NOT_BUILT (the bridge was built without MassCrowd), UNSUPPORTED_VERSION (an engine whose StateTree cannot build lane agents, before 5.5).',
    inputProps: {
      seconds: { type: 'number', minimum: 1, maximum: 600, description: 'Game seconds to watch (default 10).' },
      maxRealSeconds: { type: 'number', minimum: 10, maximum: 3600, description: 'Real seconds the watch may take (default ten times seconds plus 60); past them it ends with what it saw, timedOut true and watchedSeconds short. A software renderer can need minutes.' },
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every agent moved, on its lane, apart from the others.' },
      problems: ROWS('Each finding: check (no_agents, no_lane, off_lane, stuck, overlap), count, text, at (up to 20 [x, y, z]).'),
      agents: int('Agents seen.'), moving: int('Agents not stuck.'), meanSpeedCmS: num('Mean speed over the watch.'),
      distanceM: num('Distance all agents covered, in m.'), lanesDriven: int('Lanes some agent was on.'), lanesTotal: int('Lanes in the level.'),
      watchedSeconds: num('Game seconds watched.'), snapshots: int('Samples taken.'), wallSeconds: num('Real seconds the watch took.'),
      timedOut: { type: 'boolean', description: 'The game ran over ten times slower than asked, so the watch ended early.' },
      paths: { type: 'array', items: { type: 'array', items: { 'x-unreal-reflection-boundary': true } }, description: 'The first three agents\' positions, [x, y, z] over time.' },
    },
    plugins: MASS, effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium', editorStates: ['pie'],
    exampleInput: { action: 'verify_lane_agents', seconds: 15 },
    exampleOutput: { success: true, message: '40 agents watched 15 s: 40 moved, mean 131 cm/s on 30 of 34 lanes; ok.', verdict: 'ok' },
  }),
  buildRecord({
    id: 'build_environment.predict_streaming', action: 'predict_streaming', family: F,
    topics: ['world partition streaming', 'streaming pop in', 'fall through world', 'cells loaded along route', 'streaming budget', 'loading range check', 'fast travel streaming'],
    whenToUse: ['In Play in a World Partition level: will content along a route (a road, a flight path, a race) stream in before a traveller at that speed reaches it, and how much is loaded at once.'],
    whenNotToUse: ['The level is not World Partition.', 'The editor is not in Play (streaming cells are made when Play starts).'],
    summary: 'Predict what World Partition streams in along a route travelled at speedCmS, from the running level\'s own runtime hash (the cells a streaming source at a place would load, data layers included), changing nothing unless confirm is set. The route (points or actors in route, or the spline of the actor named by spline) is sampled every half second of travel. A cell is needed when the route comes within corridorCm of its content; its lead is the time from the first moment a source on the route targets it to the moment it is needed, and cells targeted at the first place count as loaded before play. Problems: late (lead under leadSeconds: the content may pop in, or the traveller fall through it; each row gives cell, at, neededAtSeconds, leadSeconds, actors) and not_streamed (needed, never targeted: its grid or data layer is not loaded by the source). With confirm, a streaming source is put at that many places along the route and the level streamed until done there; predictedButNotLoaded counts predicted cells still unloaded (0 confirms the prediction). Refused with NOT_PLAYING, NOT_WORLD_PARTITION, INVALID_ARGUMENT.',
    inputProps: {
      route: { type: 'array', items: { 'x-unreal-reflection-boundary': true }, description: 'Places in order: [x, y, z] or actors.' },
      spline: { type: 'string', description: 'An actor whose spline is the route (in place of route).' },
      speedCmS: { type: 'number', minimum: 1, maximum: 1000000, description: 'Travel speed in cm/s (default 600, a running character).' },
      leadSeconds: { type: 'number', minimum: 0, maximum: 600, description: 'Least time a cell must have to stream in (default 3).' },
      corridorCm: { type: 'number', minimum: 0, maximum: 100000, description: 'How near the route a cell\'s content must come to be needed (default 300).' },
      confirm: { type: 'integer', minimum: 0, maximum: 20, description: 'Places along the route to stream at for real and check (default 0).' },
    },
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every needed cell streams in in time.' },
      problems: ROWS('Each finding: check (late, not_streamed), count, text, at (rows).'),
      routeSeconds: num('Time to travel the route.'), streamingCells: int('Streaming cells in the level.'), cellsAlongRoute: int('Cells some place on the route loads.'),
      cellsNeeded: int('Cells the route comes near.'), peakCells: int('Most cells loaded for one place.'), peakActors: int('Most actors in those cells.'),
      confirmedPlaces: int('Places streamed for real (with confirm).'), predictedButNotLoaded: int('Predicted cells found unloaded there (0: the prediction holds).'),
    },
    effect: 'read', policyOverride: { raisedBy: { confirm: 'write' } }, latency: 'interactive', resources: 'medium', editorStates: ['pie'],
    exampleInput: { action: 'predict_streaming', spline: 'Road_Main', speedCmS: 3000 },
    exampleOutput: { success: true, message: '40 s of route at 3000 cm/s: 22 cells needed, at most 31 cells (812 actors) streamed at once; no problems.', verdict: 'ok' },
  }),
];
