#!/usr/bin/env node
// A lamp-lit street, lit the way a model writes it from the engine's own names: a component is named by the actor's
// property that holds it (PointLightComponent on a PointLight, whose object is LightComponent0) or by its class, in
// spawn_batch properties keys ("PointLightComponent.Intensity"), edit_component, get_component_property and the
// get_components filter; a name that matches none is refused listing the actor's components, and a key that starts with
// another component of the actor is refused naming it. (tests/mcp-tools/core/component-names.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/ComponentNames_${ts}`;
const LAMP = (n) => `MCP_StreetLamp${n}_${ts}`;
const MOON = `MCP_StreetMoon_${ts}`;
const R = 'structuredContent.result';
const lamp = (n) => ({ classPath: '/Script/Engine.PointLight', actorName: LAMP(n), location: [n * 600, 0, 420] });

const testCases = [
  { scenario: 'Setup: a street of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `ComponentNames_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },

  // === SPAWN: properties keyed from the actor ===
  { scenario: 'CREATE: three street lamps, warm and bright, keyed by the light\'s property name', toolName: 'control_actor', arguments: { action: 'spawn_batch', report: 'failures', actors: [1, 2, 3].map((n) => ({ ...lamp(n), properties: { 'PointLightComponent.Intensity': 24000, 'PointLightComponent.AttenuationRadius': 900, 'PointLightComponent.LightColor': { r: 255, g: 190, b: 120, a: 255 } } })) }, expected: 'success', assertions: [
    { path: `${R}.results`, length: 0, label: 'every lamp took its properties' },
  ] },
  { scenario: 'READ: lamp 1 glows at the spawned intensity, read by the property name', toolName: 'inspect', arguments: { action: 'get_component_property', actorName: LAMP(1), componentName: 'PointLightComponent', propertyName: 'Intensity' }, expected: 'success', assertions: [
    { path: `${R}.value`, approximately: 24000, label: 'the batch wrote the light, not a refusal' },
  ] },
  { scenario: 'CREATE: the moon, keyed by its class name', toolName: 'control_actor', arguments: { action: 'spawn_batch', report: 'failures', actors: [{ classPath: '/Script/Engine.DirectionalLight', actorName: MOON, location: [0, 0, 2000], componentName: 'DirectionalLightComponent', properties: { Intensity: 0.4 } }] }, expected: 'success', assertions: [
    { path: `${R}.results`, length: 0, label: 'the class named the light' },
  ] },

  // === EDIT: the two far lamps dimmed in one call ===
  { scenario: 'CONFIG: edit_component dims lamps 2 and 3, componentName PointLightComponent', toolName: 'control_actor', arguments: { action: 'edit_component', edit: 'set_properties', actorNames: [LAMP(2), LAMP(3)], componentName: 'PointLightComponent', properties: { Intensity: 18000 } }, expected: 'success', assertions: [
    { path: `${R}.updatedActors`, equals: 2, label: 'both lamps changed' },
  ] },
  { scenario: 'CONFIG: edit_component on one lamp, a key that starts with its own component', toolName: 'control_actor', arguments: { action: 'edit_component', edit: 'set_properties', actorName: LAMP(1), componentName: 'LightComponent0', properties: { 'PointLightComponent.SourceRadius': 12 } }, expected: 'success', assertions: [
    { path: `${R}.applied`, includes: 'PointLightComponent.SourceRadius', label: 'the prefix named the component itself' },
  ] },
  { scenario: 'READ: lamp 3 reads the dimmed intensity, a path from the actor', toolName: 'inspect', arguments: { action: 'get_component_property', actorName: LAMP(3), componentName: 'PointLightComponent', propertyPath: 'PointLightComponent.Intensity' }, expected: 'success', assertions: [
    { path: `${R}.value`, approximately: 18000, label: 'dimmed' },
  ] },
  { scenario: 'READ: get_components narrowed by the property name', toolName: 'inspect', arguments: { action: 'get_components', actorName: LAMP(1), componentNames: ['PointLightComponent'] }, expected: 'success', assertions: [
    { path: `${R}.components`, length: 1, label: 'the light found by the name the actor holds it under' },
    { path: `${R}.components.0.property`, equals: 'PointLightComponent', label: 'the row names that property' },
  ] },

  // === REFUSALS ===
  { scenario: 'ERROR: edit_component on a component the lamp has not, listing the ones it has', toolName: 'control_actor', arguments: { action: 'edit_component', edit: 'set_properties', actorName: LAMP(1), componentName: 'SpotLightComponent', properties: { Intensity: 1 } }, expected: 'error|COMPONENT_NOT_FOUND', assertions: [
    { path: 'structuredContent.message', includes: 'LightComponent0 (PointLightComponent, property PointLightComponent)', label: 'the lamp\'s component, by both names' },
  ] },
  { scenario: 'ERROR: a moon key that starts with another of its components is refused naming it', toolName: 'control_actor', arguments: { action: 'edit_component', edit: 'set_properties', actorName: MOON, componentName: 'DirectionalLightComponent', properties: { 'ArrowComponent.ArrowColor': { r: 255, g: 0, b: 0, a: 255 } } }, expected: 'error|PROPERTY_CONVERSION_FAILED', assertions: [
    { path: 'structuredContent.message', includes: 'ArrowComponent0', label: 'names the arrow as the moon\'s other component' },
    { path: 'structuredContent.message', includes: 'set ArrowColor on that component (componentName ArrowComponent)', label: 'and says what to send instead' },
  ] },
];

runToolTests('component-names', testCases, { folder: DIR });
