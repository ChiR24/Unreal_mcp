/**
 * Digital twin records (2 actions, twin family): compile_digital_twin writes MQTT data into an Actor Blueprint that
 * drives level actors, places it with its targets set, and proves it with audit_digital_twin, which delivers sample
 * messages to the compiled handler events and puts every target back.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { BP_PLUGINS, buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const FAMILY = 'twin';
const DOMAIN = 'blueprint';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const COLOR = { type: 'object', additionalProperties: false, properties: { r: { type: 'number' }, g: { type: 'number' }, b: { type: 'number' }, a: { type: 'number' } } } as const;
const BINDING = {
  type: 'object',
  additionalProperties: false,
  required: ['topic', 'target'],
  properties: {
    topic: { type: 'string', description: 'The MQTT topic filter (+ one level, # the rest), such as plant/line1/+/temperature.' },
    field: { type: 'string', description: 'A key of a JSON object payload to read: the text after its first "field": (case-sensitive, the colon right after the key), so a string value equal to the key is not taken for it. A text read, not a JSON parse: a nested key of that name written earlier is read first. Default the payload itself.' },
    target: { type: 'string', description: 'The actor driven.' },
    component: { type: 'string', description: 'Its component, by name or class (default the actor, else its first component with the member).' },
    function: { type: 'string', description: 'The setter called with the value, such as SetIntensity, SetLightColor, SetVisibility.' },
    property: { type: 'string', description: 'Or the property set (one Blueprints may write).' },
    readProperty: { type: 'string', description: 'The property that holds what the setter set, for the audit (default from its name: SetIntensity reads Intensity).' },
    map: { type: 'object', additionalProperties: false, required: ['inMin', 'inMax', 'outMin', 'outMax'], properties: { inMin: { type: 'number' }, inMax: { type: 'number' }, outMin: { type: 'number' }, outMax: { type: 'number' } }, description: 'The reading\'s range mapped onto the member\'s, clamped; for a colour the range across the ramp.' },
    threshold: { type: 'number', description: 'For a bool member: on above it (default 0.5).' },
    colors: { type: 'object', additionalProperties: false, properties: { low: COLOR, high: COLOR }, description: 'For a linear colour member: the ramp, low to high (default black to white).' },
  },
} as const;
const AUDIT_OUTPUT = {
  verdict: { type: 'string', description: 'pass, fail, or inconclusive when nothing could be driven (no twin placed, or a target that reads nothing back).' },
  failed: { type: 'integer', description: 'Checks broken.' },
  bindings: { type: 'integer', description: 'Bindings judged.' },
  samples: { type: 'integer', description: 'Payloads driven.' },
  twin: { type: 'string', description: 'The placed twin judged.' },
  rules: { ...BOUNDARY, description: 'filters, conflicts, subscribes, targets, movable, applies and restored, each {checked, failed}.' },
  bindingResults: { type: 'array', items: { ...BOUNDARY, description: '{topic, target, member, readBack, samples}.' }, description: 'Each binding.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
} as const;

export const TWIN_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'blueprint.audit_digital_twin',
    action: 'audit_digital_twin',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['check a digital twin', 'audit mqtt bindings', 'iot data not showing', 'twin does not update', 'mqtt topic wildcard wrong'],
    summary: 'Prove a digital twin as it stands; the level is left as it was. Its bindings come from the class compile_digital_twin wrote. Rules: filters (each a valid MQTT topic filter), conflicts (no two bindings whose filters some topic matches set the same member), subscribes (the event graph subscribes each filter with its handler), targets (each target exists and the placed twin holds it), movable (no static component, which never changes in game), applies (payloads below, inside and above each range, as plain values or JSON with the field among others, words for a bool, delivered as an MQTT message (a topic the filter matches) to the binding\'s own handler event, which reads it as a broker\'s would, leave the target holding what the mapping gives; a payload without the field changes nothing) and restored (every saved property of each target, of its actor and that actor\'s components, and of the twin, put back and compared whole with what it held before the samples; the level stays dirty when one was not). Refused: NOT_A_TWIN, PLUGIN_REQUIRED, ACTOR_NOT_FOUND, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A digital twin or MQTT-driven Blueprint should be checked: topics, what each message sets, and conflicts.'],
    whenNotToUse: ['Making one: compile_digital_twin.', 'General Blueprint checks: lint_graph.'],
    inputProps: { blueprintPath: P.blueprintPath, actorName: { type: 'string', description: 'The placed twin (default the first of its class).' } },
    required: ['blueprintPath'],
    outputProps: AUDIT_OUTPUT,
    effect: 'read',
    latency: 'interactive',
    resources: 'low',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'audit_digital_twin', blueprintPath: '/Game/Twins/BP_PlantTwin' },
  }),
  buildRecord({
    id: 'blueprint.compile_digital_twin',
    action: 'compile_digital_twin',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['digital twin', 'mqtt', 'iot sensor data in unreal', 'drive actors from live data', 'mqtt broker', 'factory twin', 'smart building twin', 'sensor dashboard in 3d'],
    summary: 'Make level actors follow live MQTT data, and prove it. An Actor Blueprint is written with plain nodes and the engine\'s MQTT plugin (enabled for the project): at BeginPlay it connects to host:port (BrokerPassword is set on the placed twin), and once connected subscribes each binding\'s topic filter with a handler of its own. A message\'s value is the payload itself, or the text after field\'s key in a JSON object, unquoted: true or on read 1, else its leading number. It is mapped for its member (map clamped from range to range; rounded for an integer; above threshold for a bool; along the colors ramp for a linear colour) and handed to the setter (function) or property of target, or of its component. TwinRead, TwinApply<i> and the TwinConnected and TwinMessage<i> events are plain Blueprint logic, re-runnable (a second run replaces the first). The twin is placed (actorName, at location) or reused, its targets set, and each scene component it drives made movable, in one undo step. Proved by audit_digital_twin (proof, verdict). Refused: PLUGIN_REQUIRED, INVALID_ARGUMENT (a filter, a member that takes no number, integer, bool or linear colour), ACTOR_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['Actors should reflect live sensor or machine data from an MQTT broker: lights, colours, visibility, values.'],
    whenNotToUse: ['Checking one: audit_digital_twin.', 'Data from a file or table: manage_asset data tables.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      bindings: { type: 'array', items: BINDING, description: 'What each topic drives, 1 to 64.' },
      host: { type: 'string', description: 'Broker host (default localhost).' },
      port: { type: 'integer', minimum: 1, maximum: 65535, description: 'Broker port (default 1883).' },
      username: { type: 'string', description: 'Broker user name, if it asks for one.' },
      actorName: { type: 'string', description: 'The placed twin, spawned if missing (default the Blueprint\'s name).' },
      location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description: 'Where a new twin is placed (default the origin).' },
    },
    required: ['blueprintPath', 'bindings'],
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_digital_twin on the placed twin.' },
      twin: { type: 'string', description: 'The placed twin.' },
      madeMovable: { type: 'array', items: { type: 'string' }, description: 'Static components made movable so they can change in game.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back of the placement: {undoable, transactionScope}.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    resources: 'medium',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'compile_digital_twin', blueprintPath: '/Game/Twins/BP_PlantTwin', host: 'broker.local', bindings: [{ topic: 'plant/line1/motor3/temperature', target: 'Motor3Lamp', function: 'SetLightColor', map: { inMin: 20, inMax: 90, outMin: 0, outMax: 1 }, colors: { low: { r: 0, g: 0.3, b: 1 }, high: { r: 1, g: 0, b: 0 } } }] },
  }),
];
