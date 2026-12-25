/**
 * Historical successful editor calls supplement the authored examples. Keep distinct argument shapes only while
 * they still illustrate the advertised contract. Do not invent missing data in a truncated capture.
 */
import { z } from 'zod';
import { isRecord } from '../../../../../utils/validation/type-guards.js';
import type { CapabilityExample, CapabilityRecordSource } from '../../model.js';
import { REPLY_NAME_CAPABILITIES } from '../reply-names/apply.js';
import { OBSERVED_EXAMPLES } from './observed-examples.generated.js';

/** At most this many examples per record, authored ones included: describe hands every one over. */
export const MAX_EXAMPLES_PER_RECORD = 4;

type JsonObjectValue = CapabilityExample['output'];

// The selector a describe of this example will show (McpNativeGatewayDescribeMemberExamples.cpp).
function variantOf(source: CapabilityRecordSource, input: CapabilityExample['input']): string | undefined {
  const family = source.routing.dispatchBy;
  if (!family) return undefined;
  const pair = source.legacyIds.find((p) => p.action === input.action);
  const value = Object.hasOwn(input, family.param) ? input[family.param] : pair?.folded?.[family.param];
  if (value !== undefined) return typeof value === 'string' && Object.hasOwn(family.actions, value) ? value : undefined;
  const selector = source.schemas.input.properties[family.param];
  const fallback = typeof selector === 'object' && selector !== null && 'default' in selector ? selector.default : undefined;
  return Object.keys(family.actions).find((key) => family.actions[key] === input.action)
    ?? (typeof fallback === 'string' ? fallback : undefined);
}

// The archive shortened arrays independently of the handlers. These counts describe the returned
// rows, not a pre-limit total (totalCount, folderCount, etc.). A saved page cursor is not reusable.
function completeLists(id: string, output: JsonObjectValue): boolean {
  const details = isRecord(output.details) ? output.details : {};
  if (isRecord(output.page) || isRecord(details.page)) return false;
  const matches = (rows: unknown, count: unknown) =>
    !Array.isArray(rows) || typeof count !== 'number' || rows.length === count;
  for (const key of ['actors', 'assets', 'changes', 'nodeTypes', 'roles', 'types']) {
    if (!matches(output[key], output.count)) return false;
  }
  if (id === 'blueprint.inspect_graph' && !matches(output.nodes, output.nodeCount ?? details.nodeCount)) return false;
  if ((id === 'control_actor.get_components' || id === 'inspect.get_components') &&
      !matches(output.components, output.count ?? details.count)) return false;
  return matches(output.samples, output.sampleCount);
}

// Old captures can have obsolete names, missing fields or clipped arrays. Only show examples that fit the
// documented shapes without relying on the editor's input conversions. The original capture stays untouched.
function heldToContract(source: CapabilityRecordSource): (example: CapabilityExample) => boolean {
  const { input, output } = source.schemas;
  const inputs = z.fromJSONSchema(input as z.core.JSONSchema.JSONSchema);
  const outputs = z.fromJSONSchema(output as z.core.JSONSchema.JSONSchema);
  return (example) => {
    const { action, ...sent } = example.input;
    const pair = source.legacyIds.find((candidate) => candidate.action === action);
    if (!pair || Object.entries(pair.folded ?? {}).some(([key, value]) => Object.hasOwn(sent, key) && sent[key] !== value)) return false;
    const params: Record<string, unknown> = { ...pair.folded, ...sent };
    if (Object.hasOwn(input.properties, 'action')) params.action = source.legacyIds[0].action;
    const family = source.routing.dispatchBy;
    const variant = variantOf(source, example.input);
    if (family) {
      if (variant === undefined) return false;
      // Older bounding-box captures predate the handler's boundsSource discriminator.
      if (source.id === 'inspect.query_object' && variant === 'bounding_box' &&
          !example.output.boundsSource && !(isRecord(example.output.details) && example.output.details.boundsSource)) return false;
      params[family.param] = variant;
      if (Object.keys(params).some((key) => family.declaredBy?.[key]?.includes(variant) === false)) return false;
      const needs = family.requires?.[family.actions[variant]];
      if (needs?.required?.some((key) => !Object.hasOwn(params, key))) return false;
      if (needs?.oneOf?.length && !needs.oneOf.some((key) => Object.hasOwn(params, key))) return false;
    }
    if (input.requiredOneOf?.length && !input.requiredOneOf.some((key) => Object.hasOwn(params, key))) return false;
    return completeLists(source.id, example.output) && inputs.safeParse(params).success && outputs.safeParse(example.output).success;
  };
}

function projectOutput(example: CapabilityExample, source: CapabilityRecordSource): CapabilityExample {
  const outputs = source.schemas.output.properties;
  const output: Record<string, unknown> = {};
  const extra: Record<string, unknown> = {};
  // What the contract declares stands at the top, where execute puts it, also what the capture held under details.
  const { details: held, ...top } = example.output;
  const undeclared = Object.entries(isRecord(held) ? held : {}).filter(([key, value]) => {
    const declared = Object.hasOwn(outputs, key) && !Object.hasOwn(top, key);
    if (declared) output[key] = value;
    return !declared;
  });
  if (undeclared.length > 0) output['details'] = Object.fromEntries(undeclared);
  for (const [key, value] of Object.entries(top)) (Object.hasOwn(outputs, key) ? output : extra)[key] = value;
  if (Object.keys(extra).length > 0 && Object.hasOwn(outputs, 'details')) {
    const details = typeof output['details'] === 'object' && output['details'] !== null ? output['details'] as Record<string, unknown> : {};
    output['details'] = { ...extra, ...details };
  }
  return { ...example, output: output as JsonObjectValue };
}

function shapeOf(example: CapabilityExample): string {
  return Object.keys(example.input).sort().join(',') + '|' + String(example.input['action'] ?? '');
}

export function withObservedExamples(
  source: CapabilityRecordSource,
  recorded: Readonly<Record<string, readonly CapabilityExample[]>> = OBSERVED_EXAMPLES,
): CapabilityRecordSource {
  const observed = recorded[source.id];
  if (observed === undefined || observed.length === 0 || source.examples.length >= MAX_EXAMPLES_PER_RECORD) return source;
  const shapes = new Set(source.examples.map(shapeOf));
  const examples = [...source.examples];
  const fits = heldToContract(source);
  for (const capture of observed) {
    if (examples.length >= MAX_EXAMPLES_PER_RECORD) break;
    const shape = shapeOf(capture);
    if (shapes.has(shape)) continue;
    const example = projectOutput(capture, source);
    if (!fits(example)) continue;
    shapes.add(shape);
    examples.push(example);
  }
  return examples.length === source.examples.length ? source : { ...source, examples };
}

// Describe passes examples through verbatim. Give both authored and archived replies the
// names execute adds from x-aliases, including fields inside arrays and details.
function nameFields(value: unknown, schema: unknown): void {
  if (!isRecord(schema)) return;
  if (Array.isArray(value)) {
    for (const item of value) nameFields(item, schema.items);
    return;
  }
  if (!isRecord(value) || !isRecord(schema.properties)) return;
  for (const [key, field] of Object.entries(schema.properties)) {
    if (!isRecord(field)) continue;
    const aliases = field['x-aliases'];
    if (!Object.hasOwn(value, key) && Array.isArray(aliases)) {
      const alias = aliases.find((a): a is string => typeof a === 'string' && Object.hasOwn(value, a) && value[a] !== null);
      if (alias !== undefined) value[key] = value[alias];
    }
    if (Object.hasOwn(value, key)) nameFields(value[key], field);
  }
}

// A member's describe must keep the fields its examples show and the canonical names
// of every alias the member declares, even if no captured example happened to use it.
export function withExampleOutputs(record: CapabilityRecordSource): CapabilityRecordSource {
  const source = REPLY_NAME_CAPABILITIES.includes(record.id) ? { ...record, examples: structuredClone(record.examples) } : record;
  if (source !== record) {
    for (const example of source.examples) nameFields(example.output, source.schemas.output);
  }
  const dispatchBy = source.routing.dispatchBy;
  const outputsBy = dispatchBy?.outputsBy;
  if (dispatchBy === undefined || outputsBy === undefined) return source;
  const widened: Record<string, string[]> = {};
  for (const [name, values] of Object.entries(outputsBy)) widened[name] = [...values];
  let changed = false;
  for (const example of source.examples) {
    const value = variantOf(source, example.input);
    if (value === undefined) continue;
    for (const name of Object.keys(example.output)) {
      const owners = widened[name];
      if (owners === undefined || owners.includes(value)) continue;
      owners.push(value);
      changed = true;
    }
  }
  const properties = source.schemas.output.properties;
  for (const [name, owners] of Object.entries(widened)) {
    const field = properties[name];
    if (!isRecord(field) || !Array.isArray(field['x-aliases'])) continue;
    for (const alias of field['x-aliases']) {
      if (typeof alias !== 'string' || !Object.hasOwn(properties, alias)) continue;
      for (const member of widened[alias] ?? Object.keys(dispatchBy.actions)) {
        if (owners.includes(member)) continue;
        owners.push(member);
        changed = true;
      }
    }
  }
  return changed ? { ...source, routing: { ...source.routing, dispatchBy: { ...dispatchBy, outputsBy: widened } } } : source;
}
