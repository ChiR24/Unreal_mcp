import { describe, expect, it } from 'vitest';

import { ALL_CAPABILITY_RECORDS } from './aggregate.js';
import { USER_TOPIC_IDS } from './user-topics.js';

describe('user topics', () => {
  it('names only records that exist', () => {
    const ids = new Set(ALL_CAPABILITY_RECORDS.map((record) => String(record.id)));
    for (const id of USER_TOPIC_IDS) expect(ids.has(id), id).toBe(true);
  });

  it('gives each named record more than its action name', () => {
    const byId = new Map(ALL_CAPABILITY_RECORDS.map((record) => [String(record.id), record]));
    for (const id of USER_TOPIC_IDS) expect(byId.get(id)?.discovery.topics.length ?? 0, id).toBeGreaterThan(1);
  });
});
