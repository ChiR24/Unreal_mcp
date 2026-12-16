export const DRAFT_2020_12_SCHEMA_URI = 'https://json-schema.org/draft/2020-12/schema' as const;

export const UNREAL_RELEASE_CHANNELS = ['stable', 'preview'] as const;
export const EDITOR_STATES = ['edit', 'pie', 'simulate'] as const;
export const BEHAVIOR_EFFECTS = ['read', 'write', 'destructive'] as const;
export const IDEMPOTENCY_CLASSES = ['non-idempotent', 'idempotent', 'idempotency-key'] as const;
export const POLICY_SCOPES = ['read', 'write', 'destructive', 'admin'] as const;
export const CONSENT_MODES = ['none', 'explicit', 'elevated'] as const;
export const DATA_ACCESS_CLASSES = ['none', 'project-read', 'project-write', 'engine-read'] as const;
/** What a caller held to content paths may do with a capability (policy.heldCallers): confined, its work kept to the
 *  caller's paths by the gate, the held worlds, the write barrier and the handler; refused, as it acts on the whole editor
 *  or project (records/held-callers.ts). */
export const HELD_CALLER_STANCES = ['confined', 'refused'] as const;
export const LATENCY_CLASSES = ['instant', 'interactive', 'long-running'] as const;
export const RESOURCE_CLASSES = ['low', 'medium', 'high'] as const;
export const HASH_ALGORITHM = 'sha256' as const;

/**
 * The intent families (records/intents.ts): the 12 verbs every capability is tagged with as discovery.intent, in the
 * order search and describe list them. Mirrored by McpIntentFamilies in the plugin (Search/McpSearchIntentFamilies.h).
 */
export const INTENT_FAMILIES = [
  'world.query', 'world.compile', 'asset.compile', 'rig.compile', 'sim.compile', 'render.compile', 'audio.compile',
  'logic.compile', 'verify.prove', 'patch.apply', 'job.poll', 'session.commit',
] as const;
export type IntentFamily = (typeof INTENT_FAMILIES)[number];

// Execute holds an input string whose schema sets no maxLength to this many characters (McpDefaultStringMaxLength in
// McpNativeGatewayStringLimits.h): the 1023 an FName holds, less 64 for the prefixes and suffixes handlers and the
// engine add to a name (a longer FName asserts and closes the editor). A parameter that carries long text declares
// its own maxLength: one of the two below.
export const DEFAULT_STRING_MAX_LENGTH = 959;
export const CODE_MAX_LENGTH = 1048576;
export const PROSE_MAX_LENGTH = 65536;
// manage_asset import's sourceData: the base64 of the most one call may send (McpImportUpload::MaxBytes, 3 MiB), so the
// call fits the 5 MiB body the native transport reads (McpHttpBody::MaxBodySize).
export const UPLOAD_MAX_LENGTH = 4194304;

