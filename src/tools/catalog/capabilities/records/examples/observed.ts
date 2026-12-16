/**
 * Worked examples observed on a live editor: real execute calls that succeeded, with the reply the editor gave, one per
 * variant a record folds and per distinct argument shape (observed-examples.generated.ts, harvested from the
 * integration suites' calls, run-specific names normalized). A record keeps its authored examples first; an observed
 * one is added when it shows a variant or an argument shape no authored example of the record shows.
 */
import type { CapabilityExample, CapabilityRecordSource } from '../../model.js';
import { OBSERVED_EXAMPLES } from './observed-examples.generated.js';

/** At most this many examples per record, authored ones included: describe hands every one over. */
export const MAX_EXAMPLES_PER_RECORD = 4;

type JsonObjectValue = CapabilityExample['output'];

function declared(schema: unknown): Record<string, unknown> | undefined {
  if (typeof schema !== 'object' || schema === null) return undefined;
  const properties = (schema as { properties?: unknown }).properties;
  return typeof properties === 'object' && properties !== null ? (properties as Record<string, unknown>) : undefined;
}

/**
 * The example held to the record's contract as it is now, since a contract can change after a call was recorded: an
 * input naming a parameter the closed input schema no longer has drops the example (null), and output fields the
 * output schema no longer names move under its open details object, or are left out when it has none.
 */
function toContract(example: CapabilityExample, source: CapabilityRecordSource): CapabilityExample | null {
  const input = source.schemas.input as { additionalProperties?: unknown };
  const inputs = declared(input);
  if (inputs !== undefined && input.additionalProperties === false) {
    for (const key of Object.keys(example.input)) if (key !== 'action' && !(key in inputs)) return null;
  }
  const outputs = declared(source.schemas.output);
  if (outputs === undefined) return example;
  const output: Record<string, unknown> = {};
  const extra: Record<string, unknown> = {};
  for (const [key, value] of Object.entries(example.output)) (key in outputs ? output : extra)[key] = value;
  if (Object.keys(extra).length > 0 && 'details' in outputs) {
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
  for (const recorded of observed) {
    if (examples.length >= MAX_EXAMPLES_PER_RECORD) break;
    const example = toContract(recorded, source);
    if (example === null) continue;
    const shape = shapeOf(example);
    if (shapes.has(shape)) continue;
    shapes.add(shape);
    examples.push(example);
  }
  return examples.length === source.examples.length ? source : { ...source, examples };
}

/**
 * A variant of a folded family answers with what its own examples show. routing.dispatchBy.outputsBy lists, per output
 * the variants do not all share, the variants whose record declared it; a variant whose observed reply carries such a
 * field its record never declared is added, so a describe of that variant does not hide a field its reply holds.
 */
export function withExampleOutputs(source: CapabilityRecordSource): CapabilityRecordSource {
  const dispatchBy = source.routing.dispatchBy;
  const outputsBy = dispatchBy?.outputsBy;
  if (dispatchBy === undefined || outputsBy === undefined) return source;
  const selector = dispatchBy.param;
  // The variant an example's call runs: its selector value, else the one its action pins or kept as its name.
  const variantOf = (input: CapabilityExample['input']): string | undefined => {
    const named = input[selector];
    if (typeof named === 'string') return Object.hasOwn(dispatchBy.actions, named) ? named : undefined;
    const action = input['action'];
    if (typeof action !== 'string') return undefined;
    for (const pair of source.legacyIds) {
      const pinned = pair.folded?.[selector];
      if (String(pair.action) === action && typeof pinned === 'string') return pinned;
    }
    return Object.keys(dispatchBy.actions).find((value) => String(dispatchBy.actions[value]) === action);
  };
  const widened: Record<string, string[]> = {};
  for (const [name, values] of Object.entries(outputsBy)) widened[name] = [...values];
  let changed = false;
  for (const example of source.examples) {
    const value = variantOf(example.input);
    if (value === undefined) continue;
    for (const name of Object.keys(example.output)) {
      const owners = widened[name];
      if (owners === undefined || owners.includes(value)) continue;
      owners.push(value);
      changed = true;
    }
  }
  return changed ? { ...source, routing: { ...source.routing, dispatchBy: { ...dispatchBy, outputsBy: widened } } } : source;
}
