/**
 * Exact per-action schema vocabulary for manage_interaction.
 *
 * Every parameter name below is read by a handler under
 * plugins/EngineWire/.../Private/Domains/Interaction/: the
 * McpInteraction{Components,Interface,Door,Switch,Chest,Lever,Triggers}.cpp
 * files author Blueprint assets, and McpInteractionInfo.cpp reads one back (or a
 * placed actor, by actorName). McpInteractionHandlers.cpp calls each in turn.
 * No handler changes a placed world
 * actor, so the world-actor fields (doorName, switchName, chestName, isLocked,
 * requiredKey, maxItems, location, interactionDistance, traceChannel,
 * widgetText, offsetZ, ...) are deliberately NOT declared: declaring them would
 * advertise a contract the tool cannot honour.
 *
 * `path` and `properties` are likewise absent — this parent folders assets with
 * `folder` and exposes no reflection property bag.
 *
 * A parameter name maps to exactly ONE fragment object and every action reuses
 * it, so the record-only parent derivation collapses the union to a single
 * shape instead of emitting a `oneOf`
 * (see scripts/canonical-registry/schema-merge.ts).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import type { PropertyMap } from '../properties.js';
import { str, num, bool } from '../../shared/schema-props.js';


/** Interaction parameter vocabulary, keyed by the exact payload field name. */
export const NP: PropertyMap = {
  name: P.name,
  blueprintPath: P.blueprintPath,
  actorName: P.actorName,
  lootTablePath: P.lootTablePath,
  folder: str('Folder the asset is made in (default /Game/Interactables; for a trigger /Game/Triggers, for the interface /Game/Interfaces).'),
  componentName: str('Name for the component added to the Blueprint.'),
  traceDistance: num('Interaction trace distance in world units.'),
  traceType: str('Free-text name stored in the TraceType Name variable of the Blueprint (default sphere). It does not choose or change a trace shape: the shape comes from the sphere and box components, which traceDistance and traceRadius resize.'),
  traceRadius: num('Cross-section of each box component in world units (default 50): a box gets extent traceDistance by traceRadius. Sphere components ignore it.'),
  openAngle: num('Open angle in degrees (a new door gets 90, a new chest lid 100).'),
  openTime: num('Seconds the door or lid takes to swing fully open or shut (a new door gets 0.5, a new chest 0.6).'),
  autoClose: bool('Whether it closes by itself after the last pawn leaves (default false: it stays open).'),
  autoCloseDelay: num('Seconds after the last pawn leaves before an autoClose door or lid shuts (default 3).'),
  requiresKey: bool('Whether opening requires a key.'),
  doorPath: str('Canonical /Game door actor Blueprint asset path.'),
  locked: bool('Whether the interactable starts locked.'),
  switchType: { type: 'string', enum: ['button', 'lever', 'pressure_plate'], description: 'button (the default) or lever flip on each press; pressure_plate is on only while stood on.' },
  switchPath: str('Canonical /Game switch actor Blueprint asset path.'),
  canToggle: bool('Whether the switch can toggle back off.'),
  resetTime: num('Switch reset delay in seconds.'),
  chestPath: str('Canonical /Game chest actor Blueprint asset path.'),
  triggerShape: { type: 'string', enum: ['box', 'sphere', 'capsule'], description: 'Trigger volume shape: box (the default), sphere or capsule.' },
  triggerPath: str('Canonical /Game trigger actor Blueprint asset path.'),
};

export interface InteractionActionSpec {
  readonly action: string;
  readonly summary: string;
  readonly topics?: readonly string[];
  readonly inputProps: PropertyMap;
  readonly required?: readonly string[];
  /** At least one of these must be provided; the handler needs a target. */
  readonly requiredOneOf?: readonly string[];
  readonly exampleInput: JsonObject;
  /** Only get_interaction_info reads without writing. */
  readonly read?: boolean;
  /**
   * Extra declared output fields, MERGED over the shared assetPath handle.
   * Merged rather than replaced so a record cannot accidentally drop the
   * identity handle records.test.ts requires of every capability.
   */
  readonly outputProps?: PropertyMap;
  readonly whenToUse?: readonly string[];
  readonly whenNotToUse?: readonly string[];
}

/**
 * Build one manage_interaction record. Non-input facets (output handle, editor
 * state, cost, effect) are held identical to the previous compact records so
 * the 22 records and their route metadata stay intact; only the input contract
 * becomes exact.
 */
export function interactionRecord(spec: InteractionActionSpec): CapabilityRecordSource {
  return buildRecord({
    parentTool: 'manage_interaction',
    id: `manage_interaction.${spec.action}`,
    action: spec.action,
    family: 'interaction',
    summary: spec.summary,
    topics: spec.topics,
    whenToUse: [...(spec.whenToUse ?? [])],
    whenNotToUse: [...(spec.whenNotToUse ?? [])],
    inputProps: { ...spec.inputProps },
    required: [...(spec.required ?? [])],
    requiredOneOf: spec.requiredOneOf,
    outputProps: {
      assetPath: P.assetPath,
      // Every writer saves the Blueprint it changed and says whether that worked.
      ...(spec.read === true ? {} : { saved: bool('Whether the Blueprint was saved.') }),
      ...(spec.outputProps ?? {}),
    },
    outputRequired: [],
    effect: spec.read === true ? 'read' : 'write',
    latency: 'interactive',
    resources: 'medium',
    editorStates: ['edit'],
    exampleInput: spec.exampleInput,
    exampleOutput: { success: true, message: `${spec.action} handled` },
  });
}
