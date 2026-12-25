/**
 * Component and material records: add_component, remove_component,
 * set_component_properties/set_component_property, get_component_property,
 * set_material/set_actor_material/apply_material.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';
import { DOMAIN, P } from './properties.js';
import { INSTANCED_USAGE_OUT } from '../shared/instanced-usage.js';

const FAMILY_COMPONENT = 'component';
const FAMILY_MATERIAL = 'material';
// set_material and its two aliases take one actor or many (every step of a staircase).
const MATERIAL_INPUT = {
  inputProps: {
    actorName: P.actorName,
    actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors to give the same material in one call and one undo step, in place of actorName; each is reported under results, and the actors changed under affectedActors (which the receipt lists as changes, with an actor handle each); the call fails naming any that did not take it.' },
    materialPath: P.materialPath, componentName: P.componentName, materialSlot: P.materialSlot, materialIndex: P.materialIndex, allComponents: P.allComponents,
    materials: { type: 'array', items: { type: 'string' }, minItems: 1, maxItems: 64, description: 'One material per slot in place of materialPath and materialSlot: entry i goes into slot i, "" leaves that slot as it is. Every slot is reported under slots, in one undo step; the call fails naming any slot that did not take its material. A mesh made with several material ids (an SDF part) needs this once instead of one call per slot.' },
    color: { type: 'string', maxLength: 32, description: 'A flat colour in place of materialPath: "#rrggbb", "#rgb" or a name (red, orange, yellow, green, blue, cyan, teal, purple, pink, magenta, brown, gray or grey, white, black). It becomes the material instance /Game/Materials/Colors/MI_Color_RRGGBB, the engine\'s BasicShapeMaterial with that Color, made and saved the first time and reused after (the reply\'s materialPath names it). It replaces the slot\'s material, so a textured mesh turns one flat colour. With glow the colour glows. A colour it cannot read, or color with materialPath or materials, is INVALID_ARGUMENT; no instance is made when no actor named resolves (ACTOR_NOT_FOUND).' },
    glow: { type: 'number', minimum: 0.1, maximum: 100000, description: 'Make it glow, in place of materialPath: the colour of color (white when color is not given) lit from within at this strength, kept to a tenth. It becomes the material instance /Game/Materials/Colors/MI_Glow_RRGGBB_G<glow x 10> of M_ColorGlow in the same folder (base colour Color, emissive Color x Glow), both made and saved the first time and reused after; like color it replaces the slot\'s material. The strength is absolute, so the scene\'s light decides how it looks: under a sun of S lux, about S / 3 is as bright as a white surface in that sun and several times that glows. Under the engine\'s default 10 lux sun 5 glows softly and 20 or more shines and blooms; a physically bright sun (75,000 lux) needs tens of thousands; in a dark scene 1 already glows.' },
  },
  // materialPath, materials, color or glow; the handler refuses a call with none of them.
  requiredOneOf: ['actorName', 'actorNames'],
} as const;
// set_component_property and its alias take one actor or many (a dozen fire lights each took a call for one property).
const COMPONENT_PROPERTY_INPUT = {
  inputProps: {
    actorName: P.actorName,
    actorNames: { type: 'array', items: { type: 'string' }, description: 'Several actors whose component of componentName takes the same properties in one call and one undo step, in place of actorName (a row of point lights, each its PointLightComponent). The actors changed are counted in updatedActors and listed under affectedActors (which the receipt lists as changes), names that matched no actor come back in missing, and an actor whose component did not take everything is a results row {actorName, error} that fails the call PARTIAL_FAILURE.' },
    componentName: P.componentName, properties: P.properties, propertyName: P.propertyName, value: P.value,
  },
  required: ['componentName'],
  requiredOneOf: ['actorName', 'actorNames'],
} as const;

export const COMPONENT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'add_component',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    topics: ['add component to actor', 'actor component', 'attach component to actor'],
    summary: 'Add a new component of a given type to an actor. If any requested property (or meshPath) does not apply, the call fails naming what did not, although the component was added.',
    whenToUse: ['A component must be attached to an existing actor.', 'A placed actor must spin or travel by itself, like a platform: add a RotatingMovementComponent (properties RotationRate {pitch, yaw, roll} in degrees per second) or an InterpToMovementComponent (ControlPoints: two or more {PositionControlPoint {x, y, z}, bPositionIsRelative}, Duration in seconds, and BehaviourType PingPong or Loop: the default OneShot stops at the last point).'],
    whenNotToUse: ['An existing component should be configured (use set_component_property).'],
    inputProps: {
      actorName: P.actorName, componentType: P.componentType, componentName: P.componentName, properties: P.properties,
      meshPath: { type: 'string', description: 'Static mesh asset (/Game path) to show on the new component; only a StaticMeshComponent takes one. A mesh that does not load fails the call, naming the component that was still added.' },
    },
    required: ['actorName', 'componentType'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'add_component', actorName: 'Cube1', componentType: 'PointLightComponent', componentName: 'Light1' },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'remove_component',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    summary: 'Remove a component that was added to this actor (add_component, or by hand in the editor), by its exact name (its object name, the actor\'s property that holds it, or its class when the actor has one of that class), in one undo step, leaving the level unsaved. A near miss is refused with COMPONENT_NOT_FOUND naming the closest component; a component of the actor class or its Blueprint, or the root, is refused with COMPONENT_NOT_REMOVABLE (a Blueprint one comes out with edit_scs).',
    whenToUse: ['A component must be permanently detached and removed from an actor.'],
    whenNotToUse: ['The component should only be reconfigured (use set_component_property).'],
    inputProps: { actorName: P.actorName, componentName: P.componentName },
    required: ['actorName', 'componentName'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    costLatency: 'interactive',
    exampleInput: { action: 'remove_component', actorName: 'Cube1', componentName: 'Light1' },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_component_property',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    summary: 'Set one or more properties on a named actor component. For RelativeScale3D/RelativeLocation, note that a child inherits its parent\'s scale: Unreal multiplies parent and child scale COMPONENT-WISE in the child\'s own local axes, and rotation does NOT permute which axis each factor lands on. World size = ParentScale * ChildScale * MeshExtent per local axis, and world offset = ParentScale * RelativeLocation. Under a parent scaled non-uniformly, divide the offset you want by the parent scale on that axis.',
    whenToUse: ['Component properties must be changed via a properties object or propertyName/value pair.', 'Several placed actors need the same component values (a row of lights\' colour or light function): actorNames does them in one call.'],
    whenNotToUse: ['The property should only be read (use get_component_property).'],
    ...COMPONENT_PROPERTY_INPUT,
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_component_property', actorName: 'Cube1', componentName: 'Light1', properties: { Intensity: 5.0 } },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_component_properties',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    summary: 'Alias of set_component_property. The bridge dispatches both names to the same handler.',
    whenToUse: ['Preferred when callers use the plural set_component_properties verb.'],
    whenNotToUse: ['Use set_component_property to avoid alias normalization.'],
    ...COMPONENT_PROPERTY_INPUT,
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_component_properties', actorName: 'Cube1', componentName: 'Light1', properties: { Intensity: 5.0 } },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'get_component_property',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    topics: ['value of a setting', 'nested struct member', 'no instance needed', 'blueprint component property'],
    summary: 'Read one property\'s value and type from a named component on a live actor, or from a Blueprint\'s own component (blueprintPath, no instance needed); dotted paths reach into structs.',
    whenToUse: ['A component property value must be inspected.', 'A component template on a Blueprint with no instance in the level must be read.'],
    whenNotToUse: ['The property should be changed (use set_component_property).'],
    // The handler reads blueprintPath and propertyPath as well, and its twin
    // inspect.get_component_details info:"property" already declares both. Leaving
    // them off here made the same handler strictly weaker through the spelling that
    // sits next to set_component_property, for no reason the handler enforces.
    inputProps: { actorName: P.actorName, blueprintPath: P.templateBlueprintPath, componentName: P.componentName, propertyName: P.propertyName, propertyPath: P.propertyPath },
    required: ['componentName'],
    outputProps: { value: P.value },
    outputRequired: [],
    effect: 'read',
    exampleInput: { action: 'get_component_property', actorName: 'Cube1', componentName: 'Light1', propertyName: 'Intensity' },
    exampleOutput: { success: true, message: 'Intensity = 5.0', value: 5.0 },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_material',
    domain: DOMAIN,
    family: FAMILY_MATERIAL,
    // The colour topics hold the colour names and paint/tint: an alias set_color took "change material color" from
    // set_material_parameter, and "make a cube" in a topic took "make a cube" from create_primitive.
    topics: ['assign material to mesh', 'apply material to actor', 'change actor material', 'change the floor material', 'put material on mesh', 'replace mesh material', 'set material slot',
      'make the cube or the wall red', 'color an actor red, blue or green', 'white, black, yellow, orange, purple, pink, brown or gray', 'change the color of an actor', 'paint or tint a mesh a colour',
      'make the cube or the sign glow', 'a glowing or emissive mesh', 'make a lamp, crystal or sword glow', 'make the character red or change its color', 'the player or an enemy glowing', 'make the enemies or the props different colors', 'make the wall look like brick, wood or stone'],
    summary: 'Apply a material asset to a mesh component on an actor, optionally per slot, or a material to every slot in one call (materials).',
    whenToUse: ['A material must be assigned to an actor mesh component.', 'A mesh with several material slots (an SDF part) needs a material in each: materials sets them all in one call.', 'An actor must take a plain colour (red, "#1e88e5") with no material made first: color.', 'An actor must glow (a sign, a lamp shade, a crystal): glow, with color for its colour.'],
    whenNotToUse: ['The mesh has no material slots (the assignment is a no-op).'],
    ...MATERIAL_INPUT,
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_material', actorName: 'Cube1', materialPath: '/Game/Materials/M_Glow', materialSlot: 0 },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_component_instances',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    topics: ['add instances to an instanced static mesh', 'instanced mesh instances', 'place many copies of a mesh in one component', 'spawn instanced static mesh', 'clear the instances of an instanced mesh'],
    summary: 'Add instances to a placed instanced static mesh component (InstancedStaticMeshComponent or HierarchicalInstancedStaticMeshComponent, as edit add makes one), as its Details panel\'s Instances array does: each of transforms is {location, rotation, scale}, each [x, y, z] (rotation pitch, yaw, roll; scale defaults to 1), in the component\'s space or, with worldSpace, the world\'s; clear first removes every instance it has (clear alone empties it). The reply gives added, removed and instanceCount. The materials the instances draw get the instanced static mesh usage and are saved (materialUsageSet; materialUsageMissing names any left without it). One undo step; the level is left unsaved. Refusals: ACTOR_NOT_FOUND, COMPONENT_NOT_FOUND (no instanced component, or none named componentName), AMBIGUOUS_COMPONENT (several: name one).',
    whenToUse: ['An instanced static mesh component needs its instances: a row of fence posts, a field of rocks, tiles drawn in one component.'],
    whenNotToUse: ['Foliage painted over the ground (build_environment.add_foliage).', 'Separate actors each with their own mesh (control_actor.spawn batch).'],
    inputProps: {
      actorName: P.actorName, componentName: P.componentName,
      transforms: { type: 'array', maxItems: 100000, items: { type: 'object', additionalProperties: false, properties: {
        location: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 },
        rotation: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 },
        scale: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3 } } },
        description: 'The instances to add, each {location, rotation, scale} as [x, y, z].' },
      worldSpace: { type: 'boolean', description: 'The transforms are in world space (default false: the component\'s own space).' },
      clear: { type: 'boolean', description: 'Remove every instance the component has before adding (default false).' },
    },
    required: ['actorName'],
    outputProps: INSTANCED_USAGE_OUT,
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'set_component_instances', actorName: 'Fence', componentName: 'Posts', transforms: [{ location: [0, 0, 0] }, { location: [200, 0, 0] }] },
  }),
  buildCoreRecord({
    parentTool: 'control_actor',
    action: 'set_light_flicker',
    domain: DOMAIN,
    family: FAMILY_COMPONENT,
    topics: ['make a light flicker', 'a flickering torch, candle or lamp', 'a broken light flickering or stop it flickering'],
    summary: 'Make a placed light flicker, or stop it (enabled false): every light component of actorName (or componentName) gets a light function material that dips its brightness at uneven moments, speed times a second (default 8) down to 1 - depth of its brightness (default 0.6; 1 goes dark). It works on a native PointLight, SpotLight or RectLight as on a Blueprint\'s light. The material is /Game/Materials/Lights/MLF_Flicker, made once, and each speed and depth pair an instance of it (MI_LightFlicker_S<speed x 10>_D<depth x 100>), made once and reused; stopping takes off only a flicker this made. One undo step. At Low shadow quality the engine draws no light functions (r.LightFunctionQuality 0): the light shines steady there and the reply warns. Refusals: ACTOR_NOT_FOUND, COMPONENT_NOT_FOUND (no light component), LIGHT_IS_STATIC (a baked light cannot flicker: make it Movable first).',
    whenToUse: ['A light must flicker: a torch, a candle, a broken lamp, a fire\'s glow.'],
    whenNotToUse: ['The light must change colour or brightness once (set_component_property Intensity or LightColor).'],
    inputProps: {
      actorName: P.actorName, componentName: P.componentName,
      enabled: { type: 'boolean', description: 'false stops the flicker this capability gave the light (default true).' },
      speed: { type: 'number', minimum: 0.5, maximum: 30, description: 'How fast it flickers, about that many dips a second (default 8).' },
      depth: { type: 'number', minimum: 0.05, maximum: 1, description: 'How far its brightness dips: 0.6 (the default) to 40% of it, 1 to dark.' },
    },
    required: ['actorName'],
    editorStates: ANY_EDITOR_STATE,
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    exampleInput: { action: 'set_light_flicker', actorName: 'TorchLight', speed: 10, depth: 0.5 },
  }),
];
