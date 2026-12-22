/**
 * Per-action JSON-schema property fragments for manage_gas.
 */
import type { JsonObject } from '../../../model.js';
import type { PropertyMap } from '../properties.js';
import { bool, str, num } from '../../shared/schema-props.js';

const tags = (desc: string): JsonObject => ({
  type: 'array',
  items: { type: 'string' },
  description: desc,
});
const choice = (desc: string, values: readonly string[]): JsonObject => ({
  type: 'string',
  enum: [...values],
  description: desc,
});

export const GAS_P: PropertyMap = {
  grantedAttributeSet: str('The attribute set to give: an AttributeSet Blueprint (/Game/GAS/AS_Hero) or a native AttributeSet class (/Script/MyGame.HeroAttributeSet).'),
  startingTablePath: str('A data table of AttributeMetaData rows that holds the set\'s starting values (rows named <SetClass>.<Attribute>, such as AS_Hero_C.Health, with BaseValue), or a path that holds nothing, where one with no rows is made. Default: DT_<Set>_Start beside the set, made when it is not there.'),
  componentName: str('Ability System Component name. Adding: the new component (default AbilitySystemComponent). Configuring: which one (default the Blueprint\'s own).'),
  // What configure_asc's members answer with under one name. A reply is laid out by the family's outputs, so every
  // member that sets the field declares it, in the same words: a member that left it out hid it from its own describe.
  componentUsed: str('The Ability System Component the call made, kept or changed.'),
  alreadyThere: { type: 'boolean', description: 'True when nothing was changed because it was already there: the component (add_component), or this attribute set from this table (attribute_set).' },
  replicationMode: choice('How gameplay effects replicate: Full (every effect to every client, for single player), Mixed (effects to the owning client only, cues and tags to all, for player characters) or Minimal (cues and tags only, for AI).', ['Full', 'Minimal', 'Mixed']),

  defaultValue: num('Starting base and current value of the new attribute (default 0).'),
  baseValue: num('New base and current value of the attribute (required; an omitted one used to write 0).'),

  abilityTags: tags('Gameplay tags granted to this ability.'),
  cancelAbilitiesWithTag: tags('Tags of abilities cancelled when this activates.'),
  blockAbilitiesWithTag: tags('Tags of abilities blocked while this is active.'),
  activationRequiredTags: tags('Tags required to activate this ability.'),
  activationBlockedTags: tags('Tags that block activation of this ability.'),
  costEffectPath: str('Canonical /Game path to the cost Gameplay Effect.'),
  cooldownEffectPath: str('Canonical /Game path to the cooldown Gameplay Effect.'),
  activationPolicy: choice('Net execution policy: where the ability activates.', [
    'LocalOnly', 'LocalPredicted', 'ServerOnly', 'ServerInitiated',
  ]),
  instancingPolicy: choice('How the ability is instanced.', [
    'NonInstanced', 'InstancedPerActor', 'InstancedPerExecution',
  ]),

  durationType: choice('Effect duration type.', ['Instant', 'Infinite', 'HasDuration']),
  period: num('Seconds between executions of a periodic effect (Infinite or HasDuration): its modifiers are applied once every period, and once as it is applied too unless executeOnApplication is false.'),
  executeOnApplication: bool('Whether a periodic effect (Infinite or HasDuration) also executes at the moment it is applied (true, the engine\'s default) or only once each period has passed (false). A stacking effect whose period resets on application (stackPeriodResetPolicy) executes again at every new application while this is true.'),
  modifierOperation: choice('Modifier operation applied to the attribute.', [
    'Add', 'Multiply', 'Divide', 'Override',
  ]),
  modifierMagnitude: num('Magnitude of the modifier.'),
  targetAttribute: str('Same as attributeName.'),
  modifierIndex: num('Zero-based index of the modifier to edit (default 0).'),
  magnitudeCalculationType: choice('How the magnitude is given: ScalableFloat (a fixed value, the default) or SetByCaller (supplied by the effect spec under setByCallerTag).', [
    'ScalableFloat', 'SetByCaller',
  ]),
  setByCallerTag: str('Gameplay tag keying a SetByCaller magnitude.'),

  stackingType: choice('How applications of this effect combine on one target: None (each application is an effect of its own), AggregateBySource (one stack for each actor that applies it) or AggregateByTarget (one stack on the target, whoever applies it).', [
    'None', 'AggregateBySource', 'AggregateByTarget',
  ]),
  stackLimitCount: num('Most stacks the effect holds (0: no limit). An application at the limit adds no stack, but still refreshes the duration and resets the period as the two policies say.'),
  stackDurationRefreshPolicy: choice('What a new application does to the time left: RefreshOnSuccessfulApplication (the engine\'s default) starts the duration again, so the stack lasts from the latest application; NeverRefresh leaves it running from the first.', [
    'RefreshOnSuccessfulApplication', 'NeverRefresh',
  ]),
  stackPeriodResetPolicy: choice('What a new application does to the wait for the next periodic execution: ResetOnSuccessfulApplication (the engine\'s default) starts the period again, and a periodic effect that executes on application then executes at once, so each application deals one more execution on top of the periodic ones; NeverReset keeps the running period, so a new application only raises what each execution deals.', [
    'ResetOnSuccessfulApplication', 'NeverReset',
  ]),
  stackExpirationPolicy: choice('What happens when the duration runs out: ClearEntireStack ends the effect with every stack; RemoveSingleStackAndRefreshDuration takes one stack off and starts the duration again; RefreshDuration starts the duration again and keeps every stack, so the effect never ends by itself.', [
    'ClearEntireStack', 'RemoveSingleStackAndRefreshDuration', 'RefreshDuration',
  ]),
  grantedTags: tags('Tags granted while the effect is active.'),
  applicationRequiredTags: tags('Tags required to apply this effect.'),
  removalTags: tags('Tags that cause this effect to be removed.'),
  immunityTags: tags('Tags that make a target immune to this effect.'),


  setPath: str('Canonical /Game ability set asset path.'),
  abilityClass: str('GameplayAbility class path; accepted wherever abilityPath is.'),
};
