import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { CapabilityAliasSchema } from '../../identifiers.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';
import { buildExampleInput, buildExampleOutput } from './example-values.js';
import { outputProperty } from './output-glossary.js';
import { property } from './utility-schema-pins.js';

/** The delta a utility family file declares for one action. */
export type UtilityRecordSpec = {
  readonly tool: 'manage_audio' | 'manage_networking';
  readonly action: string;
  readonly family: string;
  readonly summary: string;
  readonly topics?: readonly string[];
  readonly whenNotToUse?: readonly string[];
  readonly params?: readonly string[];
  readonly required?: readonly string[];
  readonly requiredOneOf?: readonly string[];
  readonly outputs?: readonly string[];
  readonly outputRequired?: readonly string[];
  readonly plugins?: readonly string[];
  readonly states?: readonly ('edit' | 'pie' | 'simulate')[];
  /** Features the handler needs this build to have compiled (MCP_COMPILED_FEATURE names). */
  readonly compiled?: readonly string[];
  readonly effect?: CoreRecordSpec['effect'];
  readonly safeToRetry?: boolean;
  readonly dispatchAction?: string;
  readonly resources?: CoreRecordSpec['costResources'];
};

export function utilityRecord(spec: UtilityRecordSpec): CapabilityRecordSource {
  const { tool, action, family, summary, required = [], requiredOneOf, outputRequired = [] } = spec;
  return buildCoreRecord({
    parentTool: tool,
    action,
    dispatchAction: spec.dispatchAction ?? tool,
    domain: tool === 'manage_audio' ? 'audio' : 'networking',
    family,
    topics: spec.topics,
    summary,
    whenToUse: [`Use it to ${summary.charAt(0).toLowerCase()}${summary.slice(1)}`],
    whenNotToUse: spec.whenNotToUse ?? [],
    // Utility records have their own action description. Never infer output types from input names.
    inputProps: Object.fromEntries(['action', ...(spec.params ?? [])].map(name => [name, property(name)])),
    required,
    requiredOneOf,
    outputProps: Object.fromEntries((spec.outputs ?? []).map(name => [name, outputProperty(name)])),
    outputRequired,
    exampleInput: buildExampleInput(action, family, required, requiredOneOf),
    exampleOutput: buildExampleOutput(action, family, outputRequired),
    plugins: spec.plugins,
    editorStates: spec.states,
    compiled: spec.compiled,
    effect: spec.effect ?? 'write',
    behavior: { safeToRetry: spec.safeToRetry },
    costLatency: 'interactive',
    costResources: spec.resources,
  });
}

/**
 * Append retrieval vocabulary to a record built by a positional wrapper. Topics are
 * the strongest free-text ranking field on both gateways, so this is where the words
 * a caller types ('play sound', 'replicate variable') are attached when the builder
 * signature has no room for them.
 */
export function withTopics(record: CapabilityRecordSource, topics: readonly string[]): CapabilityRecordSource {
  return { ...record, discovery: { ...record.discovery, topics: [...record.discovery.topics, ...topics] } };
}

/** Add when-not-to-use lines: a redirect for the request that lands on this record by mistake. */
export function withWhenNotToUse(record: CapabilityRecordSource, lines: readonly string[]): CapabilityRecordSource {
  return { ...record, discovery: { ...record.discovery, whenNotToUse: [...record.discovery.whenNotToUse, ...lines] } };
}

/**
 * Replace or add input properties the name-keyed pins cannot express: a field
 * whose type depends on its target (a MetaSound literal), or one no other
 * utility record shares.
 */
export function withInputProps(record: CapabilityRecordSource, props: Readonly<Record<string, JsonObject>>): CapabilityRecordSource {
  const input = record.schemas.input;
  return { ...record, schemas: { ...record.schemas, input: { ...input, properties: { ...input.properties, ...props } } } };
}

/** Declare alternate ids for a positional-wrapper record; they resolve on describe/execute and rank as the record's own names. */
export function withAliases(record: CapabilityRecordSource, aliases: readonly string[]): CapabilityRecordSource {
  return { ...record, aliases: [...record.aliases, ...aliases.map((alias) => CapabilityAliasSchema.parse(alias))] };
}
