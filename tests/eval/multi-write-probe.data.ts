// tests/eval/multi-write-probe.data.ts
// Requests that change several properties of one object, or the same property on several, in a user's own words, where
// no capability of a single domain owns the properties (a Blueprint's own variables, an actor's reflected settings, a
// component's): the answer is a write that takes a properties bag (or objectPaths) in one call and answers every write
// as a diff. Measured by multi-write-probe.test.ts. An entry lists every capability that answers it in one call.

import type { PlainProbeCase } from './plain-probe.data.js';

const OBJECT = ['inspect.set_property'];
// A Blueprint variable's default is also edit_variable's to write (one variable a call).
const DEFAULTS = ['inspect.set_property', 'blueprint.edit_variable'];
const COMPONENT = ['inspect.set_component_property', 'control_actor.edit_component', 'inspect.set_property'];

export const MULTI_WRITE_PROBE: readonly PlainProbeCase[] = [
  { query: 'set several properties on the player start at once', accepted: OBJECT },
  { query: 'set the same property on several actors at once', accepted: OBJECT },
  { query: 'write max health 150 and move speed 600 on the enemy blueprint defaults', accepted: DEFAULTS },
  { query: 'update the damage, fire rate and ammo count variables on the rifle blueprint defaults', accepted: DEFAULTS },
  { query: 'apply these property values to the actor: life span 10, can be damaged false', accepted: OBJECT },
  { query: 'edit several fields of the data asset defaults in one call', accepted: OBJECT },
  { query: 'write two class default values on a blueprint in one call', accepted: DEFAULTS },
  { query: 'set the trigger box extent to 200 and its collision profile to overlap all', accepted: COMPONENT },
  { query: 'change the point light component intensity to 5000 and its attenuation radius to 800', accepted: COMPONENT },
  { query: 'turn off cast shadows and set the mobility to movable on the lamp mesh', accepted: COMPONENT },
  { query: 'set the static mesh and the material scale on this component together', accepted: COMPONENT },
  { query: 'set several component properties at once', accepted: COMPONENT },
];
