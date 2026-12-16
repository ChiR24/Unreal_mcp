import { z } from 'zod';

import { readField } from './hashing.js';
import { isRecord } from '../../../utils/validation/type-guards.js';

/**
 * A folded family is one record standing for several handler actions. These
 * invariants keep that data self-consistent, so a fold can never dispatch an
 * action the handlers lack or accept a selector value the map cannot route:
 *   - legacyIds[0] is the advertised primary and is never folded;
 *   - a folded pair pins only declared input properties, and a pinned value
 *     honours the property's enum when it declares one;
 *   - a pair folded under a REQUIRED selector pins that selector, so a call by
 *     the old name can satisfy validation;
 *   - only a folded pair carries aliases, each one of the record's own and
 *     carried by that pair alone, so an alias names one variant;
 *   - routing.dispatchBy names a declared input property whose enum values
 *     are exactly the map's keys, every mapped action is one of the record's
 *     legacy pairs, and a mapped pair's pin agrees with the value mapping to
 *     it — the two call forms of one family dispatch the same action;
 *   - routing.dispatchBy.declaredBy names declared input properties and maps
 *     each to selector values the map can route;
 *   - routing.dispatchBy.requires is keyed by the record's legacy actions and
 *     names only declared input properties;
 *   - a variant's example (routing.dispatchBy.examples) is a call that variant
 *     accepts: it sends what the variant requires and nothing only a sibling reads;
 *   - routing.dispatchBy.describedBy names declared input properties and keys
 *     each description by a selector value the map can route.
 */
export function verifyFolding(record: Record<string, unknown>, ctx: z.RefinementCtx): void {
  const legacyIds = readField(record, 'legacyIds');
  if (!Array.isArray(legacyIds)) return;
  const schemas = readField(record, 'schemas');
  const input = isRecord(schemas) ? readField(schemas, 'input') : undefined;
  const properties = isRecord(input) && isRecord(input.properties) ? input.properties : {};
  const required = isRecord(input) && Array.isArray(input.required) ? input.required : [];
  const enumOf = (name: string): readonly unknown[] | undefined => {
    const property = readField(properties, name);
    return isRecord(property) && Array.isArray(property.enum) ? property.enum : undefined;
  };
  const hasDefault = (name: string): boolean => {
    const property = readField(properties, name);
    return isRecord(property) && 'default' in property;
  };

  const pairActions = new Set<string>();
  for (const entry of legacyIds) {
    if (isRecord(entry) && typeof entry.action === 'string') pairActions.add(entry.action);
  }
  const recordAliases = readField(record, 'aliases');
  const carried = new Set<unknown>();
  legacyIds.forEach((entry, position) => {
    if (!isRecord(entry) || !Array.isArray(entry.aliases)) return;
    const owned = entry.aliases.every((alias) => Array.isArray(recordAliases) && recordAliases.includes(alias) && !carried.has(alias));
    if (position === 0 || !isRecord(entry.folded) || !owned) {
      ctx.addIssue({
        code: 'custom',
        path: ['legacyIds', position, 'aliases'],
        message: 'only a folded pair carries aliases, each one of the record\'s aliases and on no other pair'
      });
    }
    entry.aliases.forEach((alias) => carried.add(alias));
  });
  legacyIds.forEach((entry, position) => {
    if (!isRecord(entry) || !isRecord(entry.folded)) return;
    if (position === 0) {
      ctx.addIssue({
        code: 'custom',
        path: ['legacyIds', 0, 'folded'],
        message: 'legacyIds[0] is the advertised primary and cannot be folded'
      });
    }
    for (const [name, value] of Object.entries(entry.folded)) {
      if (!Object.hasOwn(properties, name)) {
        ctx.addIssue({
          code: 'custom',
          path: ['legacyIds', position, 'folded', name],
          message: 'a folded pin must name a declared input property'
        });
        continue;
      }
      const allowed = enumOf(name);
      if (allowed !== undefined && !allowed.includes(value)) {
        ctx.addIssue({
          code: 'custom',
          path: ['legacyIds', position, 'folded', name],
          message: 'a folded pin value must be one of the property enum values'
        });
      }
    }
  });

  const routing = readField(record, 'routing');
  const dispatchBy = isRecord(routing) ? readField(routing, 'dispatchBy') : undefined;
  if (dispatchBy === undefined) return;
  // Shape errors are reported by routingSchema; only the cross-field rules live here.
  if (!isRecord(dispatchBy) || typeof dispatchBy.param !== 'string' || !isRecord(dispatchBy.actions)) return;
  const selector = dispatchBy.param;
  const selectorRequired = required.includes(selector) && !hasDefault(selector);
  const pinOf = (action: string): string | undefined => {
    for (const entry of legacyIds) {
      if (isRecord(entry) && entry.action === action && isRecord(entry.folded)
        && typeof entry.folded[selector] === 'string') {
        return entry.folded[selector];
      }
    }
    return undefined;
  };
  if (selectorRequired) {
    legacyIds.forEach((entry, position) => {
      if (position === 0 || !isRecord(entry) || !isRecord(entry.folded)) return;
      if (pinOf(String(entry.action)) === undefined) {
        ctx.addIssue({
          code: 'custom',
          path: ['legacyIds', position, 'folded', selector],
          message: `a pair folded under the required selector '${selector}' must pin that selector, or a call by its old name cannot satisfy validation`
        });
      }
    });
  }
  const allowed = enumOf(selector);
  if (allowed === undefined) {
    ctx.addIssue({
      code: 'custom',
      path: ['routing', 'dispatchBy', 'param'],
      message: 'dispatchBy.param must name a declared input property that declares an enum'
    });
    return;
  }
  const keys = Object.keys(dispatchBy.actions);
  const allowedValues = allowed.filter((value): value is string => typeof value === 'string');
  const missing = allowedValues.filter((value) => !keys.includes(value));
  const extra = keys.filter((key) => !allowedValues.includes(key));
  if (missing.length > 0 || extra.length > 0) {
    ctx.addIssue({
      code: 'custom',
      path: ['routing', 'dispatchBy', 'actions'],
      message: `dispatchBy.actions keys must equal the enum of '${selector}' `
        + `(missing: ${missing.join(', ') || 'none'}; extra: ${extra.join(', ') || 'none'})`
    });
  }
  if (isRecord(dispatchBy.declaredBy)) {
    for (const [name, values] of Object.entries(dispatchBy.declaredBy)) {
      if (!Object.hasOwn(properties, name) || !Array.isArray(values) || !values.every((value) => keys.includes(String(value)))) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'declaredBy', name],
          message: 'declaredBy must name a declared input property and map it to selector values dispatchBy.actions routes'
        });
      }
    }
  }
  if (isRecord(dispatchBy.outputsBy)) {
    const schemas = readField(record, 'schemas');
    const output = isRecord(schemas) ? readField(schemas, 'output') : undefined;
    const outputs = isRecord(output) && isRecord(output.properties) ? output.properties : {};
    for (const [name, values] of Object.entries(dispatchBy.outputsBy)) {
      if (!Object.hasOwn(outputs, name) || !Array.isArray(values) || !values.every((value) => keys.includes(String(value)))) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'outputsBy', name],
          message: 'outputsBy must name a declared output property and map it to selector values dispatchBy.actions routes'
        });
      }
    }
  }
  if (isRecord(dispatchBy.examples)) {
    for (const [value, example] of Object.entries(dispatchBy.examples)) {
      const names = isRecord(example) ? Object.keys(example) : [];
      if (!keys.includes(value) || !isRecord(example) || example[selector] !== value || !names.every((name) => Object.hasOwn(properties, name))) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'examples', value],
          message: 'a variant example must be keyed by a selector value dispatchBy.actions routes, carry that value, and name declared input properties only'
        });
        continue;
      }
      // A describe of the variant shows this example first: it must be a call the variant itself accepts. One that
      // left out what the variant requires failed as written, and one that sent a sibling's parameter was warned.
      const requirement = isRecord(dispatchBy.requires) ? dispatchBy.requires[String(dispatchBy.actions[value])] : undefined;
      const listed = (list: unknown): string[] => (Array.isArray(list) ? list.filter((name): name is string => typeof name === 'string') : []);
      const everyVariant = isRecord(input) ? listed(input.required).filter((name) => name !== 'action' && name !== selector) : [];
      const missing = [...everyVariant, ...(isRecord(requirement) ? listed(requirement.required) : [])].filter((name) => !names.includes(name));
      const oneOf = isRecord(requirement) ? listed(requirement.oneOf) : [];
      if (oneOf.length > 0 && !oneOf.some((name) => names.includes(name))) missing.push(oneOf.join('|'));
      const readers = isRecord(dispatchBy.declaredBy) ? dispatchBy.declaredBy : {};
      const unread = names.filter((name) => Array.isArray(readers[name]) && !(readers[name] as unknown[]).includes(value));
      if (missing.length > 0 || unread.length > 0) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'examples', value],
          message: `the example of variant '${value}' must be a call that variant accepts `
            + `(missing: ${missing.join(', ') || 'none'}; not read by it: ${unread.join(', ') || 'none'})`
        });
      }
    }
  }
  if (isRecord(dispatchBy.describedBy)) {
    for (const [name, byValue] of Object.entries(dispatchBy.describedBy)) {
      if (!Object.hasOwn(properties, name) || !isRecord(byValue) || !Object.keys(byValue).every((value) => keys.includes(value))) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'describedBy', name],
          message: 'describedBy must name a declared input property and key each description by a selector value dispatchBy.actions routes'
        });
      }
    }
  }
  if (isRecord(dispatchBy.requires)) {
    for (const [action, requirement] of Object.entries(dispatchBy.requires)) {
      const names = isRecord(requirement) ? [requirement.required, requirement.oneOf].flatMap((list) => (Array.isArray(list) ? list : [])) : [];
      if (!pairActions.has(action) || !names.every((name) => typeof name === 'string' && Object.hasOwn(properties, name))) {
        ctx.addIssue({
          code: 'custom',
          path: ['routing', 'dispatchBy', 'requires', action],
          message: 'requires must be keyed by one of the record\'s legacy actions and name declared input properties'
        });
      }
    }
  }
  for (const [value, action] of Object.entries(dispatchBy.actions)) {
    if (typeof action !== 'string') continue;
    if (!pairActions.has(action)) {
      ctx.addIssue({
        code: 'custom',
        path: ['routing', 'dispatchBy', 'actions', value],
        message: 'a dispatchBy action must be one of the record\'s legacy pairs: its folded legacy actions or its primary'
      });
      continue;
    }
    const pin = pinOf(action);
    if (pin !== undefined && pin !== value) {
      ctx.addIssue({
        code: 'custom',
        path: ['routing', 'dispatchBy', 'actions', value],
        message: `the pair for '${action}' pins selector '${selector}' to '${pin}', but dispatchBy maps '${value}' to it; the two call forms of one family must dispatch the same action`
      });
    }
  }
}
