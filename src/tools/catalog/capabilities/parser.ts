import { ZodError } from 'zod';

import { CapabilityCatalogSchema } from './catalog-schema.js';
import { computeCapabilityHashes } from './hashing.js';
import type { CapabilityCatalog, CapabilityRecord } from './model.js';
import { CapabilityRecordSourceSchema } from './record-schema.js';
import { COMPENSATION } from './records/compensation.js';
import { withComposes } from './records/composes.js';
import { withHeldCallers } from './records/held-callers.js';
import { withExampleOutputs, withObservedExamples } from './records/examples/observed.js';
import { withIntent } from './records/intents.js';
import { withReplyNames } from './records/reply-names/apply.js';
import { withUserTopics } from './records/user-topics.js';

function escapeToken(segment: PropertyKey): string {
  return String(segment).replace(/~/g, '~0').replace(/\//g, '~1');
}

function toJsonPointer(path: readonly PropertyKey[]): string {
  if (path.length === 0) return '';
  return `/${path.map(escapeToken).join('/')}`;
}

export function capabilityErrorPointers(error: unknown): readonly string[] {
  if (!(error instanceof ZodError)) return [''];
  const pointers = new Set<string>();
  for (const issue of error.issues) {
    if (issue.code === 'unrecognized_keys') {
      for (const key of issue.keys) {
        pointers.add(toJsonPointer([...issue.path, key]));
      }
      continue;
    }
    pointers.add(toJsonPointer(issue.path));
  }
  return [...pointers];
}

// User topics (records/user-topics.ts), reply names (records/reply-names), what a caller held to paths may do (records/held-callers.ts), compensation, the intent family (one the source leaves out is derived) and worked examples observed on a live editor
// are attached here, before hashing, so the hashes cover them.
export function createCapabilityRecord(source: unknown): CapabilityRecord {
  const validated = withHeldCallers(withExampleOutputs(withObservedExamples(withComposes(withIntent(withReplyNames(withUserTopics(CapabilityRecordSourceSchema.parse(source))))))));
  const compensation = COMPENSATION.get(validated.id);
  const enriched = compensation === undefined
    ? validated
    : { ...validated, behavior: { ...validated.behavior, compensation } };
  const hashes = computeCapabilityHashes(enriched);
  return { ...enriched, hashes };
}

export function parseCapabilityCatalog(catalog: unknown): CapabilityCatalog {
  return CapabilityCatalogSchema.parse(catalog);
}
