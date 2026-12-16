import { z } from 'zod';

import {
  BEHAVIOR_EFFECTS,
  CONSENT_MODES,
  DATA_ACCESS_CLASSES,
  EDITOR_STATES,
  HELD_CALLER_STANCES,
  IDEMPOTENCY_CLASSES,
  INTENT_FAMILIES,
  LATENCY_CLASSES,
  POLICY_SCOPES,
  RESOURCE_CLASSES,

} from './constants.js';
import {
  CapabilityAliasSchema,
  CapabilityIdSchema,
  LegacyActionNameSchema,
  LegacyToolNameSchema,
} from './identifiers.js';
import { Draft202012ObjectSchemaSchema, jsonObjectSchema } from './json-schema.js';
import { getParentToolMetadata } from './records/parent-metadata.js';

const HEX64 = /^[0-9a-f]{64}$/;

export const hashesSchema = z.strictObject({
  algorithm: z.literal('sha256'),
  schema: z.string().regex(HEX64, 'expected 64-char lowercase hex sha256'),
  content: z.string().regex(HEX64, 'expected 64-char lowercase hex sha256')
});

const discoveryFields = {
  domain: z.string(),
  family: z.string(),
  topics: z.array(z.string()),
  summary: z.string(),
  whenToUse: z.array(z.string()),
  whenNotToUse: z.array(z.string()),
  // The lower-level capabilities this one plans and applies as one job (records/composes.ts).
  composes: z.array(CapabilityIdSchema).min(1).optional()
};
// A source may name its intent family; records/intents.ts derives it otherwise, so every final record carries one.
const sourceDiscoverySchema = z.strictObject({ ...discoveryFields, intent: z.enum(INTENT_FAMILIES).optional() });
const discoverySchema = z.strictObject({ ...discoveryFields, intent: z.enum(INTENT_FAMILIES) });

const exampleSchema = z.strictObject({
  title: z.string(),
  input: jsonObjectSchema,
  output: jsonObjectSchema
});

const availabilitySchema = z.strictObject({
  requiredPlugins: z.array(z.string()),
  editorStates: z.array(z.enum(EDITOR_STATES)),
  // Role ids (MVVM.Binding.Source) or a role table's domain (MVVM: every role in it that is not optional); a version is
  // never a requirement.
  roles: z.array(z.string().regex(/^[A-Za-z][A-Za-z0-9]*(\.[A-Za-z][A-Za-z0-9]*)*$/u)).min(1).optional(),
  compiled: z.array(z.string().regex(/^[A-Z][A-Z0-9_]*$/u)).min(1).optional(),
  // Opt-in integrations (McpCapabilitySwitches.cpp names them), off until a person turns them on.
  switches: z.array(z.string().regex(/^[A-Z][A-Za-z0-9]*$/u)).min(1).optional()
});

const behaviorSchema = z.strictObject({
  effect: z.enum(BEHAVIOR_EFFECTS),
  idempotency: z.enum(IDEMPOTENCY_CLASSES),
  longRunning: z.boolean(),
  safeToRetry: z.boolean(),
  compensation: z.union([
    z.strictObject({ inverse: z.array(CapabilityIdSchema).min(1) }),
    z.strictObject({ guidance: z.string().min(1) })
  ]).optional(),
  // reply field -> "$params.<input>": the gateway compares them after a successful write (receipt verified/mismatches).
  readBack: z.strictObject({
    compare: z.record(z.string().regex(/^[A-Za-z][A-Za-z0-9]*$/u), z.string().regex(/^\$params\.[A-Za-z][A-Za-z0-9]*$/u))
      .refine((compare) => Object.keys(compare).length > 0, 'compare names at least one field')
  }).optional()
});

const policySchema = z.strictObject({
  requiredScope: z.enum(POLICY_SCOPES),
  consent: z.enum(CONSENT_MODES),
  dataAccess: z.enum(DATA_ACCESS_CLASSES),
  raisedBy: z.record(z.string().min(1), z.enum(POLICY_SCOPES)).optional(),
  consentRaisedBy: z.record(z.string().min(1), z.enum(CONSENT_MODES)).optional(),
  heldCallers: z.enum(HELD_CALLER_STANCES).optional(),
  heldRefusedActions: z.array(z.string().min(1)).min(1).optional(),
  heldRefusedParams: z.array(z.string().min(1)).min(1).optional()
});

const costSchema = z.strictObject({
  latency: z.enum(LATENCY_CLASSES),
  resources: z.enum(RESOURCE_CLASSES)
});

const dispatchBySchema = z.strictObject({
  param: z.string().min(1),
  actions: z.record(z.string().min(1), LegacyActionNameSchema),
  declaredBy: z.record(z.string().min(1), z.array(z.string().min(1)).min(1)).optional(),
  outputsBy: z.record(z.string().min(1), z.array(z.string().min(1)).min(1)).optional(),
  requires: z.record(z.string().min(1), z.strictObject({
    required: z.array(z.string().min(1)).min(1).optional(),
    oneOf: z.array(z.string().min(1)).min(1).optional()
  })).optional(),
  examples: z.record(z.string().min(1), jsonObjectSchema).optional(),
  describedBy: z.record(z.string().min(1), z.record(z.string().min(1), z.string().min(1))).optional()
});

const isCanonicalParent = (tool: string): boolean => {
  try {
    getParentToolMetadata(tool);
    return true;
  } catch {
    return false;
  }
};

const routingSchema = z.strictObject({
  parentTool: LegacyToolNameSchema.refine(isCanonicalParent, 'parentTool is not one of the 23 canonical tools'),
  dispatchAction: LegacyActionNameSchema,
  dispatchBy: dispatchBySchema.optional()
});

const legacyIdSchema = z.strictObject({
  tool: LegacyToolNameSchema,
  action: LegacyActionNameSchema,
  folded: jsonObjectSchema.optional(),
  aliases: z.array(CapabilityAliasSchema).min(1).optional()
});

// The parent action enum and the gateway's legacy-pair index are derived from
// `legacyIds` and from nothing else, so a record declaring none would ship
// searchable and callable by canonical id while `describe` never names its
// action. The empty case is refused here rather than discovered at the gateway.
const legacyIdsSchema = z
  .array(legacyIdSchema)
  .min(1, 'a capability must declare the legacyIds pair it is reachable through');

/** A final record's discovery: the intent family is required there. */
export const recordDiscoverySchema = discoverySchema;

export const sourceShape = {
  id: CapabilityIdSchema,
  aliases: z.array(CapabilityAliasSchema),
  legacyIds: legacyIdsSchema,
  discovery: sourceDiscoverySchema,
  schemas: z.strictObject({
    input: Draft202012ObjectSchemaSchema,
    output: Draft202012ObjectSchemaSchema
  }),
  examples: z.array(exampleSchema),
  availability: availabilitySchema,
  behavior: behaviorSchema,
  policy: policySchema,
  cost: costSchema,
  routing: routingSchema
};
