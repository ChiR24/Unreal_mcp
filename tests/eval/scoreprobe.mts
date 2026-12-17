import { nativeSearchRanker } from './native-rerank.js';
import { finalRegistryRecords } from './fixtures.js';
finalRegistryRecords();
const q = 'count down from ten';
const top = nativeSearchRanker(q, 5);
console.log('top5:', top.map(String));
