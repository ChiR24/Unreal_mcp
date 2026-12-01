/**
 * manage_ai records, shard 5 of 5: the 2 model-checking verifiers, verify_state_tree and verify_quests.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { STATE_TREE, aiRecord } from './builder.js';
import { AI } from './properties.js';
import { bool, num, str, strArr } from '../../shared/schema-props.js';

const A = AI;
const MAX_STATES = num('Most system states the search visits (1000 to 4000000, default 1000000); past it the verdict is inconclusive.');
const VERDICT = str('sound (nothing found and the search finished), issues, or inconclusive (maxStates reached first).');
const PLAY = strArr('A step of the play.', 'The steps of a play that shows it, shortest first found.');

export const AI_VERIFY_RECORDS: readonly CapabilityRecordSource[] = [
  aiRecord({
    action: 'verify_state_tree',
    summary: 'Prove what a State Tree can and cannot do, by searching every play of it: its states and transitions read from the asset\'s editor data as a finite system and explored exhaustively (5.x execution semantics: selection tries children in order, tick, event and delegate transitions go before completion leaf to root, a completion with no transition taken sends the tree back to the root, linked subtrees open a frame). What the search cannot know (a condition, an event, a task\'s result, a delay) is taken both ways. Reports states no play reaches, transitions no play takes (dead), whether a selection can fail (selectionStop), whether a part of the tree is a sink it can never leave, whether the tree can finish, and a linked subtree that links back into itself; each with the shortest play that shows it. Read-only.',
    topics: ['state tree', 'unreachable state', 'dead transition', 'stuck ai', 'model checking', 'verify ai logic'],
    use: 'A State Tree must be checked for states it never enters, transitions it never takes, or places it gets stuck, before play.',
    avoid: 'Use add_state_tree_state and add_state_tree_transition to change the tree itself.',
    props: { stateTreePath: A.stateTreePath, maxStates: MAX_STATES },
    required: ['stateTreePath'], effect: 'read', plugins: STATE_TREE,
    out: {
      verdict: VERDICT,
      unreachable: strArr('A state name.', 'States no play selects.'),
      deadTransitions: { type: 'array', description: 'Transitions no play takes: {state, index, trigger, target}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      selectionStop: bool('Whether a selection can find no state and stop the tree.'),
      selectionStopPlay: PLAY,
      sink: bool('Whether the tree can reach states it can never leave nor finish from.'),
      sinkPlay: PLAY,
      sinkPath: str('The active path, root to leaf joined by /, of the sink.'),
      finishes: bool('Whether some play finishes the tree.'),
      finishPlay: PLAY,
      linkLoop: bool('Whether linked subtrees can link back into themselves past the engine\'s frame depth.'),
      stateCount: num('States read.'), states: num('System states visited.'), exhausted: bool('Whether the search finished.'), ms: num('Milliseconds searched.'),
    },
    example: { stateTreePath: '/Game/AI/ST_Guard' },
    result: 'issues: 1 unreachable state (Flee), 1 dead transition',
  }),
  aiRecord({
    action: 'verify_quests',
    summary: 'Prove that every required quest can be finished, in some order of play and in every order: quests given inline (quests[]) or as a Data Table\'s rows (dataTable), each with name, requires, forbids, grants and revokes (facts: names, tags or rows) and required (default true) and repeatable (default false) flags, searched exhaustively over the facts they set. Reports each quest\'s shortest play that finishes it, the required quests no play finishes (unreachable), and those some play makes impossible (stranded: a soft lock, with the play that causes it). 1 to 200 quests. Read-only.',
    topics: ['quests', 'soft lock', 'quest dependencies', 'progression', 'unfinishable quest', 'model checking'],
    use: 'A quest line must be checked for quests that cannot be finished or that an order of play locks out.',
    avoid: 'Use verify_dialogue (manage_interaction) for a dialogue graph.',
    props: {
      quests: { type: 'array', description: 'The quests inline: {name, requires[], forbids[], grants[], revokes[], required, repeatable}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      dataTable: str('A Data Table whose rows are the quests (the row name is the name unless a name column is given), instead of quests.'),
      startFacts: strArr('A fact.', 'Facts true when play starts.'),
      maxStates: MAX_STATES,
    },
    requiredOneOf: ['quests', 'dataTable'], effect: 'read',
    out: {
      verdict: VERDICT,
      quests: { type: 'array', description: 'Per quest: {name, required, reachable, play[], softLockPlay[]}.', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } },
      unreachable: strArr('A quest name.', 'Required quests no play finishes.'),
      stranded: strArr('A quest name.', 'Required quests some play makes impossible.'),
      facts: num('Distinct facts.'), states: num('States visited.'), exhausted: bool('Whether the search finished.'), ms: num('Milliseconds searched.'),
    },
    example: { quests: [{ name: 'FindKey', grants: ['Key'] }, { name: 'OpenGate', requires: ['Key'] }] },
    result: 'sound: 2 quest(s), every required one can be finished in every order',
  }),
];
