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
