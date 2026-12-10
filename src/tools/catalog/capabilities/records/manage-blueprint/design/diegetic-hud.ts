/**
 * Diegetic HUD records (2 actions, widget-diegetic family): compile_diegetic_hud shows a Widget Blueprint in the world
 * on an Actor Blueprint, sized so its text can be read at a distance, faded past it and turned to the camera, or drawn
 * on the screen over it at a constant size (space screen); audit_diegetic_hud proves one.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord, WIDGET_PLUGINS } from '../helpers.js';
import { P } from '../properties.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const FAMILY = 'widget-diegetic';
const DOMAIN = 'widget';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const PAIR = { type: 'array', items: { type: 'number' } } as const;
const COMMON_INPUT = {
  blueprintPath: P.blueprintPath,
  componentName: { type: 'string', description: 'The Widget Component (default DiegeticHUD); a Blueprint may carry several, each by its own name.' },
  resolutions: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 6, description: 'Screens the text must be read on, each "WxH" (default 1920x1080 and 1280x720); the one that shows it smallest sets the size.' },
} as const;
const AUDIT_FIELDS = {
  component: { type: 'string' },
  space: { type: 'string', description: 'world or screen.' },
  widgetPath: { type: 'string', description: 'The Widget Blueprint it shows.' },
  facing: { type: 'string', description: 'fixed, camera_yaw or camera.' },
  scale: { type: 'number', description: 'cm per Slate unit.' },
  drawSize: { ...PAIR, description: 'Its render size in Slate units.' },
  desiredSize: { ...PAIR, description: 'The size the widget lays out at.' },
  panelSize: { ...PAIR, description: 'Width and height in the world, cm (world space only).' },
  readDistance: { type: 'number' },
  fadeDistance: { type: 'number' },
  fieldOfView: { type: 'number', description: 'The camera\'s horizontal field of view it was sized for, degrees.' },
  cameraAspectRatio: { type: 'number', description: 'The camera\'s aspect ratio it was sized for.' },
  keeps: { type: 'string', description: 'What the projection holds as the screen changes shape (the project\'s aspect ratio axis constraint, or the camera\'s override): horizontal, vertical or major axis.' },
  smallestText: { type: 'string', description: 'The smallest visible text, by name.' },
  smallestPoints: { type: 'number' },
  legible: { type: 'array', items: { ...BOUNDARY, description: '{resolution, pixelsAtReadDistance, legibleTo}: the smallest text\'s height at the read distance and the farthest it holds minTextPixels.' } },
} as const;

export const WIDGET_DIEGETIC_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'blueprint.audit_diegetic_hud',
    action: 'audit_diegetic_hud',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['check name tag size', 'check world space ui', 'health bar over enemy too small', 'floating text unreadable', 'world widget clips into wall', 'diegetic ui review'],
    summary: 'Prove a diegetic HUD on an Actor Blueprint, writing nothing. Rules: wiring (a Widget Component in the space it was compiled for showing a Widget Blueprint, two-sided, no collision, its fade and facing graph there, at the scale it was solved for); fits (its draw size holds the widget\'s laid-out size, so nothing is cut off); legible (its smallest visible text at least minTextPixels tall at the read distance on each of resolutions, fading out only past it; on the screen its points times the DPI scale, at any distance); backed (every text on an opaque panel or a button, or with an outline or a shadow: the world behind it is unknown); clear (each placed instance\'s panel, over the turn it makes to face the camera, inside no other actor; a screen-space one is inside nothing). Refused: NOT_COMPILED (no such HUD), NOT_AN_ACTOR_BLUEPRINT, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A floating name plate, health bar or in-world screen should be checked for size, readability and clipping into the level.'],
    whenNotToUse: ['Making one: compile_diegetic_hud.', 'A screen-space HUD: audit_widget or audit_ui_theme.'],
    inputProps: COMMON_INPUT,
    required: ['blueprintPath'],
    outputProps: {
      verdict: { type: 'string', description: 'pass or fail.' },
      failed: { type: 'integer' },
      ...AUDIT_FIELDS,
      texts: { type: 'integer', description: 'Visible texts in the widget.' },
      placed: { type: 'integer', description: 'Instances placed in the level that were checked for clearance.' },
      rules: { ...BOUNDARY, description: 'wiring, fits, legible, backed and clear, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    effect: 'read',
    latency: 'interactive',
    resources: 'low',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'audit_diegetic_hud', blueprintPath: '/Game/Enemies/BP_Grunt', componentName: 'NamePlate' },
  }),
  buildRecord({
    id: 'blueprint.compile_diegetic_hud',
    action: 'compile_diegetic_hud',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['diegetic ui', 'world space widget', 'name tag over player', 'screen space name plate', 'health bar above enemy', 'floating name plate', 'widget component', 'in world screen', 'ammo counter on gun', 'hologram ui', '3d ui panel'],
    summary: 'Show a Widget Blueprint in the world on an Actor Blueprint (a health bar over an enemy, a counter on a weapon, a terminal\'s screen) as a world-space Widget Component, sized by how it will be seen: the widget is laid out for its draw size (or drawSize), and the component is scaled so the smallest visible text is at least minTextPixels tall (its em) at readDistance on every one of resolutions, as the engine projects the player\'s view (the camera\'s field of view, and its aspect ratio where the project keeps the vertical field of view, the default; the camera is cameraBlueprintPath\'s camera component, else the player camera manager\'s defaults, each overridable); a panel that would have to be wider than maxWidth is refused (PANEL_TOO_LARGE, naming the width it needs). Placed at offset under attachTo (a component of the Blueprint, else its root; one already there keeps its place), two-sided, translucent, without collision or shadow. Each frame, from the first player\'s camera, it fades out from readDistance to readDistance x (1 + fadeBand), hidden past it, and unless facing is fixed turns to the camera about the vertical axis (camera_yaw) or fully (camera). With space screen it is drawn on the screen instead, its bottom centre over the offset point, at its draw size scaled by the project\'s DPI curve, so a name tag keeps its size however far its actor is (still faded past readDistance); its smallest text must be at least minTextPixels on each of resolutions there, else TEXT_TOO_SMALL names the points it needs; facing, rotation, maxWidth and the camera fields only size or turn a world panel and are refused with it. Written from a recipe as plain nodes with its tuning as variables (<component>ReadDistance, FadeDistance, Facing...); re-runnable; compiled and saved. Proved by audit_diegetic_hud (proof, verdict). With keepPlayTest each placed actor is also kept as a Play test of the level, seen from the player at its one Player Start: shown when well inside its read distance, hidden when well past its fade distance. Refused: PANEL_TOO_LARGE, TEXT_TOO_SMALL, INVALID_ARGUMENT, NOT_FOUND (no Widget Blueprint), NOT_AN_ACTOR_BLUEPRINT, COMPONENT_FAILED.',
    whenToUse: ['A widget belongs in the game world rather than on the screen: a name plate or health bar over a character, a readout on a prop, a screen on a wall.', 'A name tag or health bar that follows a character but keeps one size on the screen (space screen).'],
    whenNotToUse: ['Checking one: audit_diegetic_hud.', 'A HUD drawn on the screen: create_hud_widget.'],
    inputProps: {
      ...COMMON_INPUT,
      widgetPath: P.widgetPath,
      space: { type: 'string', enum: ['world', 'screen'], description: 'world (default): a panel in the level, scaled for readDistance and turned by facing; screen: drawn on the screen over the offset point at its draw size, the same size at every distance.' },
      attachTo: { type: 'string', description: 'A scene component of the Blueprint to attach to (default its root).' },
      offset: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Where it sits relative to what it is attached to, cm (default [0, 0, 120]).' },
      facing: { type: 'string', enum: ['fixed', 'camera_yaw', 'camera'], description: 'Turned to the camera about the vertical axis (camera_yaw, default), fully (camera), or not at all (fixed).' },
      rotation: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'fixed: [pitch, yaw, roll] relative to its parent.' },
      readDistance: { type: 'number', minimum: 50, maximum: 100000, description: 'The farthest the text must be read from, cm (default 1500).' },
      fadeBand: { type: 'number', minimum: 0.01, maximum: 4, description: 'How far past readDistance it fades out, as a share of it (default 0.25).' },
      minTextPixels: { type: 'number', minimum: 6, maximum: 200, description: 'The smallest text\'s height on screen at readDistance, pixels (default 18).' },
      cameraBlueprintPath: { type: 'string', description: 'The player\'s pawn or character Blueprint: its camera component\'s field of view and aspect ratio (and axis override) size the HUD.' },
      fieldOfView: { type: 'number', minimum: 5, maximum: 170, description: 'The camera\'s horizontal field of view, degrees (default the camera\'s, else the player camera manager\'s, 90).' },
      cameraAspectRatio: { type: 'number', minimum: 0.2, maximum: 6, description: 'The camera\'s aspect ratio (default the camera\'s, else the player camera manager\'s, 4:3).' },
      maxWidth: { type: 'number', minimum: 1, maximum: 100000, description: 'The widest the panel may be, cm (default 500).' },
      drawSize: { type: 'array', items: { type: 'number' }, minItems: 2, maxItems: 2, description: 'Its render size in Slate units (default the size the widget lays out at).' },
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath', 'widgetPath'],
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass or fail.' },
      proof: { ...BOUNDARY, description: 'audit_diegetic_hud on what was written.' },
      ...AUDIT_FIELDS,
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'Its tuning variables: {name, status}.' },
      ...PLAY_TEST_OUT,
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    latency: 'interactive',
    resources: 'medium',
    plugins: WIDGET_PLUGINS,
    exampleInput: { action: 'compile_diegetic_hud', blueprintPath: '/Game/Enemies/BP_Grunt', widgetPath: '/Game/UI/WBP_NamePlate', componentName: 'NamePlate', readDistance: 2000 },
  }),
];
