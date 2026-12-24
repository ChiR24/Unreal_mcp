/**
 * Shared JSON-Schema property fragments for inspect records.
 *
 * Mirrors the canonical inspect-tool.ts input schema descriptions so each
 * record's closed input schema stays aligned with the public tool contract.
 * Property-only module; no records are constructed here.
 */
import type { JsonObject } from '../../model.js';
import { str, bool, num } from '../shared/schema-props.js';

type Prop = JsonObject;

const arrStr = (description: string): Prop => ({ type: 'array', items: { type: 'string' }, description });

export const P = {
  objectPath: str('Object path of the world actor or asset (e.g. /Game/Maps/Demo.Demo_PersistentLevel).'),
  runtimeObjectPath: str('Object path of the world actor or asset (e.g. /Game/Maps/Demo.Demo_PersistentLevel); while PIE runs, GameInstance, GameMode, GameState, PlayerController, PlayerPawn, PlayerState or HUD names that object of the running game, and a live widget goes by the name control_editor simulate_input widget_list reports (WBP_HUD_C_0 or WBP_HUD; its widgets are properties: CoinBox.RenderTransform).'),
  actorName: str('World actor name to inspect.'),
  actorNames: arrStr('Several world actors to act on in one call, in place of actorName; names not found are listed back.'),
  name: str('Actor name identifier (alias of actorName).'),
  propertyName: str('Property to read or write: a name, or a dotted path through structs and object references at any depth (BodyInstance.CollisionEnabled). On an actor the path may start with a component\'s name, including one added in the level (MyAudio.VolumeMultiplier). A bare name that is not on the object itself resolves to the one struct member carrying it. Give this or propertyPath.'),
  // get_property and set_property alone take an entry of a list, map or set in brackets (McpNestedPropElements.cpp).
  propertyNameWithElements: str('Property to read or write: a name, or a dotted path through structs and object references at any depth (BodyInstance.CollisionEnabled), where one entry of a list, map or set is named in brackets: by index (Items[2].Damage), by a field of the entry (ScalarParameterValues[ParameterInfo.Name=Roughness].ParameterValue; a value with spaces in double quotes) or by a map key (Tags[Boss]). Matching is exact and case-sensitive: a miss lists the entries there are, several matches are refused (AMBIGUOUS_KEY_MATCH), and a set\'s entry is read-only. On an actor the path may start with a component\'s name, including one added in the level (MyAudio.VolumeMultiplier). A bare name that is not on the object itself resolves to the one struct member carrying it. Give this or propertyPath.'),
  propertyPath: str('Same as propertyName (a name or dotted path); used when propertyName is absent. Give this or propertyName.'),
  componentName: str('Component on the actor: its object name (LightComponent0), the actor\'s property that holds it (PointLightComponent), or its class when the actor has one of that class.'),
  className: str('Class name or /Script/ class path to inspect.'),
  classPath: str('Class asset path (alias of className).'),
  tag: str('Actor tag to match.'),
  filter: str('Only actors whose label, object name or class name holds this text (any case); a whole object path names that one actor.'),
  snapshotName: str('Snapshot name for create/restore.'),
  blueprintPath: str('Blueprint asset /Game path (for CDO/component inspection without spawning).'),
  detailed: bool('Return detailed property/component information.'),
  propertyNames: arrStr('Specific property names to include.'),
  componentNames: arrStr('Components to describe on each listed actor, each named as componentName names one (default: all, at most 12); a camera and a spring arm are always among them.'),
  value: { description: 'Property value to set, in the form get_property reads back: a number, string or bool, {"X": 0, "Y": 0, "Z": 100} for a vector, an object of its fields for any other struct (one left out stays as it is), an object or asset path, an array for an Array or Set, and a JSON object of key: value for a Map ({"Apple": 3}), which replaces the whole map. An actor\'s ActorLocation, ActorRotation or ActorScale3D takes {x, y, z} ({pitch, yaw, roll}) or exactly three numbers; any other value is refused (INVALID_VALUE).' } as Prop,
  valueRead: { description: 'The value read; its type follows the property: three numbers for a vector or a rotator, an object of its fields for any other struct, the path for an asset or an object.' } as Prop,
  structPath: str('UserDefinedStruct asset /Game path to introspect.'),
  limit: num('Maximum objects to return (default 100).'),
  offset: num('Matching objects to skip before the first one returned, for paging (default 0); hasMore says whether more follow.'),
  markDirty: bool('Default true: mark the package dirty and save an asset package. false leaves the package untouched and unsaved, so the change lives in memory only.'),
  format: str('Exporter format by file extension, default T3D (the text form of the object); fails with EXPORT_FAILED when no exporter for that format handles the object.'),
  outputPath: str('File to also write the export to, inside the project (relative to it, or absolute under it), e.g. Saved/Exports/Actor.t3d. A path outside the project is refused with INVALID_PATH.'),
} as const;
