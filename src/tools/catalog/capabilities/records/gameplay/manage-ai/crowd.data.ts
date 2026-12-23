/**
 * Crowd records (4 actions), answered by the EngineWireGameplayAI domain pack
 * (plugins/EngineWire/Source/EngineWireGameplayAI/Private/Crowd/): verify_smart_objects, place_smart_objects,
 * verify_crowd_schedule, plan_crowd_schedule.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const POINT = (description: string): JsonObject => ({ 'x-unreal-reflection-boundary': true, description });

const AGENT = {
  objects: { type: 'array', items: { type: 'string' }, description: 'Only the smart objects on these actors (labels or names; default every one in the level).' },
  agentRadiusCm: { type: 'number', minimum: 0, description: 'The agent\'s capsule radius in cm (default the navmesh agent\'s).' },
  agentHalfHeightCm: { type: 'number', minimum: 0, description: 'The agent\'s capsule half height in cm (default half the navmesh agent\'s height).' },
};
const SCHEDULE = {
  schedule: {
    type: 'array', description: 'The crowd\'s day: rows of how many agents do an activity from one hour to another (past midnight when to is earlier).',
    items: {
      type: 'object', additionalProperties: false, required: ['activity', 'from', 'to', 'agents'],
      properties: {
        activity: { type: 'string', description: 'A gameplay tag the slots for it carry (Crowd.Eat).' },
        from: { type: 'number', minimum: 0, maximum: 24, description: 'Start hour.' },
        to: { type: 'number', minimum: 0, maximum: 24, description: 'End hour.' },
        agents: { type: 'integer', minimum: 0, description: 'Agents doing it.' },
      },
    },
  },
  home: POINT('Where the agents live: an actor or [x, y, z]; each agent gets its own spot on the navmesh round it.'),
  agents: { type: 'integer', minimum: 0, description: 'The crowd\'s size (default the most the schedule needs at once).' },
  walkSpeedCmS: { type: 'number', minimum: 10, description: 'Walk speed in cm/s (default the agent Blueprint\'s Max Walk Speed, else 600).' },
  secondsPerHour: { type: 'number', minimum: 1, description: 'Game seconds to a schedule hour (default 60).' },
  arriveWithinPercent: { type: 'number', minimum: 1, maximum: 100, description: 'How much of a period an agent may spend walking to its place before it is late (default 25).' },
  startHour: { type: 'number', minimum: 0, maximum: 24, description: 'The hour when the game starts, the agents at home (default the first row\'s start).' },
};
const PROBLEM_ROWS = ROWS('Each finding: check, count, text, at (up to 64 {x, y, z, what}).');
const SCHEDULE_OUT = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every agent has a place each period and gets there in time.' },
  problems: PROBLEM_ROWS,
  judged: { type: 'string', description: 'The plan actor judged, or best.' },
  agents: NUM('Agents.'),
  periods: ROWS('Each period: from, to (hh:mm), demand {activity: agents}, short (what could not be placed), worstWalkSeconds, allowedSeconds.'),
  worstWalkSeconds: NUM('The slowest walk of the day.'), totalWalkSeconds: NUM('All walks together.'),
  bestWorstWalkSeconds: NUM('The slowest walk of the best plan on today\'s slots.'), bestTotalWalkSeconds: NUM('Its walks together.'),
  usableSlots: NUM('Slots an agent can use.'), walkSpeedCmS: NUM('The walk speed used.'), secondsPerHour: NUM('Game seconds to an hour.'), ms: NUM('Milliseconds the call took.'),
};
const OBJECTS_OUT = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every slot can be used.' },
  problems: PROBLEM_ROWS,
  objects: NUM('Smart Object components.'), slots: NUM('Their slots.'), usable: NUM('Slots an agent can use.'),
  byActivity: OBJ('Usable slots per activity tag.'), from: OBJ('The point reachability was judged from, {x, y, z}.'), agentRadiusCm: NUM('The agent radius used.'), ms: NUM('Milliseconds the call took.'),
};

export const AI_CROWD_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_smart_objects', action: 'verify_smart_objects', family: 'ai',
    topics: ['smart objects', 'smart object slots', 'npc cannot use bench', 'smart object unreachable', 'crowd activities'],
    summary: 'Judge whether an agent can use each smart object slot in the level, changing nothing. Each Smart Object component\'s definition places its slots (as GetSlotWorldTransform does), each with the activity tags a request matches (slot and object tags, merged by the definition\'s policy). Problems: no_definition, no_slots, no_behavior (no behaviour definition on the slot nor a default: the engine refuses the definition), disabled, off_navmesh (no navmesh within three agent radii), blocked (the agent\'s capsule there overlaps the level, the object itself ignored), unreachable (no navmesh path from from, else not joined to the largest group of slots), crowded (two usable slots nearer than two agent radii), untagged. byActivity counts usable slots per tag. Refused with NO_SMART_OBJECTS, ACTOR_NOT_FOUND, SMARTOBJECTS_PLUGIN_NOT_ENABLED.',
    whenToUse: ['NPCs do not use benches, seats or counters, or a crowd schedule needs slots.', 'After moving smart objects or rebuilding navigation.'],
    whenNotToUse: ['Slots should be made (place_smart_objects).', 'A crowd\'s day should be checked (verify_crowd_schedule).'],
    inputProps: { ...AGENT, from: POINT('Where reachability is judged from: an actor or [x, y, z].') },
    required: [],
    outputProps: OBJECTS_OUT,
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'verify_smart_objects' },
    exampleOutput: { success: true, message: '4 smart objects, 11 slots, all usable.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.place_smart_objects', action: 'place_smart_objects', family: 'ai',
    topics: ['add smart object slots', 'make benches usable', 'seats for npcs', 'smart object activity tags'],
    summary: 'Give actors in the level smart object slots for activities, and prove them with verify_smart_objects. Each entry\'s actor gets a Smart Object component with its own definition (definitionFolder/SOD_<label>, saved) whose slots carry the activity tags (registered in the project\'s tag table when new), a default behaviour definition (behaviorClass) and the definition\'s world-condition schema. The slots are the spots given ({offset on the actor, yaw}), or slots of them found round the actor: candidates every 5 degrees just outside its bounds where the navmesh is, the agent\'s capsule fits and an agent can walk there from from (default the level\'s first Player Start; with neither, the largest group of them the navmesh joins), so a pocket boxed in behind the actor is left out, picked spread out (farthest-point sampling) and facing the actor. A rerun rewrites the definition. Refused with ACTOR_NOT_FOUND, NO_ROOM, INVALID_ARGUMENT, PIE_ACTIVE, SMARTOBJECTS_PLUGIN_NOT_ENABLED.',
    whenToUse: ['A level needs places for NPCs to sit, eat, work or queue.'],
    whenNotToUse: ['Only a check is wanted (verify_smart_objects).', 'A Blueprint (not a level actor) should get a component (add_smart_object_component).'],
    inputProps: {
      objects: {
        type: 'array', description: 'The actors to give slots.',
        items: {
          type: 'object', additionalProperties: false, required: ['actor'],
          properties: {
            actor: { type: 'string', description: 'The actor\'s label or name.' },
            activity: { type: 'string', description: 'The gameplay tag its slots are for.' },
            activities: { type: 'array', items: { type: 'string' }, description: 'More tags.' },
            slots: { type: 'integer', minimum: 1, maximum: 64, description: 'How many slots to find round it (default 1).' },
            spots: {
              type: 'array', description: 'The slots instead of a count.',
              items: {
                type: 'object', additionalProperties: false, required: ['offset'],
                properties: {
                  offset: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: '[x, y, z] in the actor\'s frame.' },
                  yaw: { type: 'number', description: 'Which way the slot faces, in degrees from the actor\'s forward.' },
                },
              },
            },
          },
        },
      },
      definitionFolder: { type: 'string', description: 'Where the definitions go (default /Game/AI/SmartObjects).' },
      behaviorClass: { type: 'string', description: 'The default behaviour definition class a new definition gets (default the first loaded of the GameplayBehavior, GameplayInteraction and Mass smart object behaviour definitions).' },
      agentRadiusCm: AGENT.agentRadiusCm, agentHalfHeightCm: AGENT.agentHalfHeightCm,
      from: POINT('Where agents come from: an actor or [x, y, z] (default the level\'s first Player Start); slots found round an actor are ones an agent can walk to from there, and verify_smart_objects judges them from there.'),
    },
    required: ['objects'],
    outputProps: {
      objects: ROWS('Each actor: actor, definition, slots, behavior (the default behaviour class given).'),
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'verify_smart_objects\'s verdict on them.' },
      verify: OBJ('verify_smart_objects\'s full reply on them.'),
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'place_smart_objects', objects: [{ actor: 'Cafe_Table', activity: 'Crowd.Eat', slots: 4 }] },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_crowd_schedule', action: 'verify_crowd_schedule', family: 'ai',
    topics: ['crowd schedule', 'npc daily routine', 'npcs late', 'not enough seats', 'mass crowd smart objects', 'day night schedule'],
    summary: 'Judge whether a crowd\'s day works on the level\'s smart objects, changing nothing. The schedule\'s rows split the day into periods; at each period\'s start every agent walks (navmesh path at walkSpeedCmS) to a usable slot of an activity the period needs or to its home, placed by a min-cost flow that keeps the slowest walk least, then total walking least. Given schedule (with home), the best such plan is judged; else the plan actor plan_crowd_schedule placed (plan, default CrowdSchedule_<name>) is judged on the slots as they are now and against the best plan. Problems: over_capacity (a period needs more agents for an activity than usable slots carry it), unreachable, late (a walk over arriveWithinPercent of its period, including the next morning\'s), stale (a stored place no longer a usable slot of its activity), double_booked, unstaffed (an agent index no actor, or more than one, follows), understaffed (an activity the stored plan sends fewer agents to in a period than the schedule asks for, past what today\'s slots allow), slow (the stored plan\'s slowest walk more than tolerancePercent over the best). Refused with ACTOR_NOT_FOUND, NOT_A_CROWD_SCHEDULE, NO_SMART_OBJECTS, HOME_OFF_NAVMESH, INVALID_ARGUMENT, SMARTOBJECTS_PLUGIN_NOT_ENABLED.',
    whenToUse: ['NPCs should follow a daily routine on benches, desks, counters.', 'After smart objects or the level changed under a crowd plan.'],
    whenNotToUse: ['The plan should be made (plan_crowd_schedule).', 'Only the slots should be checked (verify_smart_objects).'],
    inputProps: { ...SCHEDULE, ...AGENT, plan: { type: 'string', description: 'The plan actor to judge when no schedule is given.' }, name: { type: 'string', description: 'The crowd\'s name (default Crowd).' }, tolerancePercent: { type: 'number', minimum: 0, description: 'How much slower than the best the stored plan\'s slowest walk may be (default 10).' } },
    required: [],
    outputProps: SCHEDULE_OUT,
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_crowd_schedule', schedule: [{ activity: 'Crowd.Work', from: 9, to: 17, agents: 4 }], home: 'Houses' },
    exampleOutput: { success: true, message: 'The schedule: 4 agents over 3 periods, the slowest walk 6.2 s (best 6.2 s); every agent has a place and gets there in time.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.plan_crowd_schedule', action: 'plan_crowd_schedule', family: 'ai',
    topics: ['npc daily routine', 'crowd ai', 'npcs use smart objects', 'town life simulation', 'schedule npcs', 'plan where a crowd goes during the day'],
    summary: 'Plan a crowd\'s day on the level\'s smart objects (as verify_crowd_schedule: at each period\'s start each agent to a slot of an activity the period needs or home, the slowest walk least, then the total) and put it in the game: an actor labelled CrowdSchedule_<name> of the Blueprint at blueprintPath (default /Game/AI/BP_CrowdSchedule) holds the plan, and its pure ScheduleTargetAt(Index, Seconds) gives agent Index its place, facing and activity for a game time. agentBlueprint (a Character) gets FollowCrowdSchedule: every tick it asks the plan and walks there with SimpleMoveToLocation when the place changes, keeps the activity in CrowdActivity, and once there faces the slot and spawns an obstacle actor where it stands (<agentBlueprint>_Obstacle beside it, saved: a nav modifier the size of its capsule, Null area; each agent Blueprint its own; another asset already there is the project\'s and is never taken over; a plan that cannot be made puts it back as it was), destroyed before its next move, so no one is pinned against a seated agent at a bench or counter; a level navmesh built Static is switched to Dynamic Modifiers Only so those holes are cut in the game. With spawnAgents (default true) its agents are placed at their homes with their CrowdIndex and avoidance on; a rerun replaces the plan and the agents. Plain Blueprint nodes that run in a packaged game. The reply carries verify: verify_crowd_schedule on the placed plan. Refused with ACTOR_NOT_FOUND, NOT_A_CHARACTER, NO_SMART_OBJECTS, HOME_OFF_NAVMESH, INVALID_ARGUMENT (also a blueprintPath at the agent\'s obstacle or at any crowd\'s seat obstacle), ASSET_EXISTS (another asset where the agent\'s obstacle is kept; nothing is changed), PIE_ACTIVE, SMARTOBJECTS_PLUGIN_NOT_ENABLED.',
    whenToUse: ['A level needs NPCs living a daily routine on its smart objects.'],
    whenNotToUse: ['Only a check is wanted (verify_crowd_schedule).'],
    inputProps: {
      ...SCHEDULE, ...AGENT,
      name: { type: 'string', description: 'The crowd\'s name (default Crowd).' },
      blueprintPath: { type: 'string', description: 'The plan Blueprint (default /Game/AI/BP_CrowdSchedule).' },
      agentBlueprint: { type: 'string', description: 'The Character Blueprint the agents are.' },
      spawnAgents: { type: 'boolean', description: 'Place the agents at their homes (default true).' },
    },
    required: ['schedule', 'home'],
    outputProps: {
      plan: { type: 'string', description: 'The plan actor.' }, blueprint: { type: 'string', description: 'The plan Blueprint.' },
      compiled: { type: 'boolean', description: 'The plan Blueprint compiled with the CrowdSchedule behaviour.' }, saved: { type: 'boolean', description: 'It was saved.' },
      agents: NUM('Agents.'), periods: NUM('Periods of the day.'), spawned: NUM('Agents placed in the level.'),
      leftOut: { type: 'string', description: 'For a caller held to paths, present when a level outside them is loaded: agents an earlier run placed there were not replaced.' },
      agent: OBJ('The agent Blueprint\'s behaviour report: blueprint, compiled, saved, obstacle (the obstacle Blueprint), navmesh (each navmesh\'s runtime generation, and any switched from Static).'),
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'verify_crowd_schedule\'s verdict.' },
      verify: OBJ('verify_crowd_schedule\'s full reply on the placed plan.'),
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'plan_crowd_schedule', schedule: [{ activity: 'Crowd.Work', from: 9, to: 17, agents: 4 }], home: 'Houses', agentBlueprint: '/Game/NPC/BP_Villager' },
  }),
];
