import type {
  BEHAVIOR_EFFECTS,
  CONSENT_MODES,
  DATA_ACCESS_CLASSES,
  EDITOR_STATES,
  HASH_ALGORITHM,
  HELD_CALLER_STANCES,
  IntentFamily,
  IDEMPOTENCY_CLASSES,
  LATENCY_CLASSES,
  POLICY_SCOPES,
  RESOURCE_CLASSES,

} from './constants.js';
import type {
  CapabilityAlias,
  CapabilityId,
  LegacyActionName,
  LegacyToolName
} from './identifiers.js';

export type JsonPrimitive = string | number | boolean | null;
export type JsonValue = JsonPrimitive | JsonObject | readonly JsonValue[];
export type JsonObject = { readonly [key: string]: JsonValue };

export type Draft202012ObjectSchema = JsonObject & {
  readonly $schema: 'https://json-schema.org/draft/2020-12/schema';
  readonly type: 'object';
  readonly properties: JsonObject;
  readonly required: readonly string[];
  readonly additionalProperties: boolean | JsonObject;
  /**
   * At-least-one-of: at least one of the listed property names must be
   * present in a validated value. NOT true XOR - supplying more than one
   * listed property is valid at the schema level (a native handler may
   * still reject the combination, which is a handler contract, not a
   * schema keyword). Names must reference declared `properties` entries.
   * The keyword is presence-only: an empty-string value (or `null`) still
   * satisfies the group at the schema level; handlers enforce non-empty
   * values separately.
   */
  readonly requiredOneOf?: readonly string[];
};

export type LegacyCapabilityId = {
  readonly tool: LegacyToolName;
  readonly action: LegacyActionName;
  /**
   * Present when this pair was folded into the record's primary operation.
   * The object pins the selector parameters the old name implied, so a call
   * by the old name validates against the folded contract and dispatches
   * unchanged. A folded pair stays callable but is not advertised in the
   * parent action enum.
   */
  readonly folded?: JsonObject;
  /**
   * The record aliases the folded member declared: a call by one of them runs
   * this pair, as a call by the old name does. Without it an alias such as
   * blueprint.add_component_to_blueprint named no variant of its family.
   */
  readonly aliases?: readonly CapabilityAlias[];
};

export type CapabilityDiscovery = {
  readonly domain: string;
  readonly family: string;
  /** The intent family (records/intents.ts). Derived when the source leaves it out; always set on a final record. */
  readonly intent?: IntentFamily;
  readonly topics: readonly string[];
  readonly summary: string;
  readonly whenToUse: readonly string[];
  readonly whenNotToUse: readonly string[];
  /** The lower-level capabilities this one plans and applies as one job (records/composes.ts). */
  readonly composes?: readonly string[];
};

export type CapabilitySchemas = {
  readonly input: Draft202012ObjectSchema;
  readonly output: Draft202012ObjectSchema;
};

export type CapabilityExample = {
  readonly title: string;
  readonly input: JsonObject;
  readonly output: JsonObject;
};

export type CapabilityAvailability = {
  readonly requiredPlugins: readonly string[];
  readonly editorStates: readonly (typeof EDITOR_STATES)[number][];
  /**
   * Engine roles (Resources/EngineRoles/*.json ids, or a table's domain for every role in it that is not optional) the
   * handler reaches by reflection. Where one of them resolves to
   * nothing on the running engine (its plugin is off, or this engine has no such class or member), search and describe
   * read the capability unavailable and execute refuses it FEATURE_UNAVAILABLE, naming the role and why.
   */
  readonly roles?: readonly string[];
  /**
   * Features this build of the plugin must have compiled for the handler to exist, by the names its sources register
   * with MCP_COMPILED_FEATURE inside each feature's own compile guard. A build that left one out (an engine or package
   * without it) reads the capability unavailable in search and describe, and execute refuses it FEATURE_UNAVAILABLE.
   */
  readonly compiled?: readonly string[];
  /**
   * Opt-in integrations the capability belongs to, by the switch names the plugin knows
   * (MCP/Gateway/Availability/McpCapabilitySwitches.cpp; EpicMcp is Epic's Unreal MCP). A person turns a switch on in
   * project settings or the editor's environment, never automation. While one is off the capability is not in the
   * catalog: search and describe listings leave it out, an exact describe says how to turn it on, and execute refuses it
   * SWITCHED_OFF.
   */
  readonly switches?: readonly string[];
};

/** How to reverse a successful call: an inverse capability, or a manual cleanup note. */
export type CapabilityCompensation =
  | { readonly inverse: readonly CapabilityId[] }
  | { readonly guidance: string };

/**
 * A write whose reply carries what it wrote as read back afterwards: each reply field named here is compared with the
 * input that set it ("$params.<name>"), and the receipt says verified, or which fields differ (mismatches).
 */
export type CapabilityReadBack = { readonly compare: Readonly<Record<string, string>> };

export type CapabilityBehavior = {
  readonly effect: (typeof BEHAVIOR_EFFECTS)[number];
  readonly idempotency: (typeof IDEMPOTENCY_CLASSES)[number];
  readonly longRunning: boolean;
  readonly safeToRetry: boolean;
  readonly compensation?: CapabilityCompensation;
  readonly readBack?: CapabilityReadBack;
};

export type CapabilityBehaviorSource = CapabilityBehavior;

export type CapabilityPolicy = {
  readonly requiredScope: (typeof POLICY_SCOPES)[number];
  readonly consent: (typeof CONSENT_MODES)[number];
  readonly dataAccess: (typeof DATA_ACCESS_CLASSES)[number];
  /** Input parameters that, when a call sends them, demand a stricter scope as well as requiredScope (never
   *  instead: membership is exact-set): sample_motion's inputs press keys in the game, so they also need write. A
   *  parameter sent as nothing (false, null, an empty list or object) raises nothing, here and in consentRaisedBy. */
  readonly raisedBy?: Readonly<Record<string, (typeof POLICY_SCOPES)[number]>>;
  /** Input parameters that, when a call sends them, demand a stricter consent than the record's own: sample_motion's
   *  calls run functions as call_actor_function does, so they need its elevated grant (describe with that param mints
   *  one). */
  readonly consentRaisedBy?: Readonly<Record<string, (typeof CONSENT_MODES)[number]>>;
  /** What a caller held to content paths may do with this capability (records/held-callers.ts): `refused` when it acts
   *  on the whole editor or project (its settings, plugins, preferences, files outside content, processes, other
   *  callers' work), which no path check sees; `confined` when what it changes stays within the caller's paths. Every
   *  record that changes something and names no content path declares it; the pre-queue gate refuses a `refused` one
   *  (PATH_NOT_PERMITTED) before it is queued. */
  readonly heldCallers?: (typeof HELD_CALLER_STANCES)[number];
  /** For a `confined` record: the folded handler actions a held caller is still refused, as they act on the whole
   *  editor or project while the others do not (configure_editor's set_preferences saves the editor's preferences). */
  readonly heldRefusedActions?: readonly string[];
  /** For a `confined` record: input parameters that, when a call sends them (as policy.raisedBy counts sending), make it
   *  act on the whole editor or project, so a held caller sending one is refused (configure_upscaler's persist writes
   *  DefaultEngine.ini). */
  readonly heldRefusedParams?: readonly string[];
};

export type CapabilityCost = {
  readonly latency: (typeof LATENCY_CLASSES)[number];
  readonly resources: (typeof RESOURCE_CLASSES)[number];
};

/**
 * Selects the bridge action from one selector parameter's value, so a single
 * record stands for a family of handler actions that differ only by that
 * value. Keys are the selector's declared enum values; every action is one of
 * the record's folded legacy actions, so nothing is dispatched that the
 * handlers did not already implement.
 */
export type CapabilityDispatchBy = {
  readonly param: string;
  readonly actions: { readonly [value: string]: LegacyActionName };
  /**
   * Parameter -> the selector values whose variant declares it, for every
   * parameter the variants do not all share. A call that omits the selector
   * runs the one variant its parameters point to (see inferSelector).
   */
  readonly declaredBy?: { readonly [param: string]: readonly string[] };
  /**
   * Output field -> the selector values whose variant declares it, for every
   * output the variants do not all share. A describe of one variant lists that
   * variant's outputs only.
   */
  readonly outputsBy?: { readonly [output: string]: readonly string[] };
  /**
   * Dispatched action -> what that action's own record requires beyond the
   * union schema, which keeps only what every variant requires: a draw
   * without location passed the gateway and failed in the engine.
   */
  readonly requires?: { readonly [action: string]: CapabilityVariantRequirement };
  /**
   * Selector value -> that variant's own example as a call of this record: its
   * record's example with the selector in place of its old action name. The
   * record's examples hold one variant's; a describe of one variant shows its own.
   */
  readonly examples?: { readonly [value: string]: JsonObject };
  /**
   * Parameter -> selector value -> that variant's own description of the parameter, where it differs from the one
   * the union schema keeps (the first variant's): `amount` is bloom intensity for one variant and a share of the
   * screen for another. A describe of one variant shows its own.
   */
  readonly describedBy?: { readonly [param: string]: { readonly [value: string]: string } };
};

export type CapabilityVariantRequirement = {
  readonly required?: readonly string[];
  /** At least one of these must be sent, as in requiredOneOf. */
  readonly oneOf?: readonly string[];
};

export type CapabilityRouting = {
  readonly parentTool: LegacyToolName;
  readonly dispatchAction: LegacyActionName;
  readonly dispatchBy?: CapabilityDispatchBy;
};

export type CapabilityHashes = {
  readonly algorithm: typeof HASH_ALGORITHM;
  readonly schema: string;
  readonly content: string;
};

export type CapabilityRecordSource = {
  readonly id: CapabilityId;
  readonly aliases: readonly CapabilityAlias[];
  readonly legacyIds: readonly LegacyCapabilityId[];
  readonly discovery: CapabilityDiscovery;
  readonly schemas: CapabilitySchemas;
  readonly examples: readonly CapabilityExample[];
  readonly availability: CapabilityAvailability;
  readonly behavior: CapabilityBehaviorSource;
  readonly policy: CapabilityPolicy;
  readonly cost: CapabilityCost;
  readonly routing: CapabilityRouting;
};

export type CapabilityRecord = CapabilityRecordSource & {
  readonly hashes: CapabilityHashes;
};

export type CapabilityCatalog = readonly CapabilityRecord[];
