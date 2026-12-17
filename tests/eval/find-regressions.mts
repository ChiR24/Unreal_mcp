import { finalRegistryRecords } from './fixtures.js';
import { nativeSearchRanker } from './native-rerank.js';
import { PLAIN_PROBE } from './plain-probe.data.js';
// ensure fixtures initialized
finalRegistryRecords();
const misses = [];
for (const entry of PLAIN_PROBE) {
  const top = String(nativeSearchRanker(entry.query, 3)[0]);
  if (!entry.accepted.includes(top)) {
    const top3 = nativeSearchRanker(entry.query, 3).map(String);
    misses.push({ query: entry.query, accepted: entry.accepted, top3 });
  }
}
console.log('misses:', misses.length);
for (const m of misses.slice(0, 10)) console.log(JSON.stringify(m));
