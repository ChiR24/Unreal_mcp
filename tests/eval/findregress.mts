import { finalRegistryRecords } from './fixtures.js';
import { nativeSearchRanker } from './native-rerank.js';
import { PLAIN_PROBE } from './plain-probe.data.js';
finalRegistryRecords();
const misses: any[] = [];
for (const entry of PLAIN_PROBE) {
  const top3 = nativeSearchRanker(entry.query, 3).map(String);
  if (!entry.accepted.includes(top3[0])) {
    misses.push({ query: entry.query, accepted: entry.accepted, top3 });
  }
}
console.log('misses:', misses.length);
for (const m of misses.slice(0, 200)) console.log(JSON.stringify(m));
