/**
 * Agents sharing one editor: leases the pre-queue gate holds writes to, what each agent changed, one agent's changes
 * rolled back alone, and branches set aside and merged back. The plugin's Core/Swarm holds them.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';
const DOM = 'project';
const FAM = 'agents';
const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const ROWS = { type: 'array', items: ROW } as const;
const AGENTS = 'Agents are told apart by their callers (the capability principal), so each agent needs its own token or profile.';

export const SWARM_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT, action: 'lease', domain: DOM, family: FAM, editorStates: ANY_EDITOR_STATE,
    topics: ['lease', 'lock an asset for an agent', 'reserve a folder', 'agents editing the same level', 'avoid conflicting edits', 'multi agent'],
    summary: `Take, release or list leases: while a caller holds one, another caller's write that names a leased folder, asset or actor is refused before it is queued (LEASE_HELD, retryable), reads never. What a write names is read from its payload as the path gate reads it (every /Game path; a folder covers what is under it) and from its actor fields (actorName, actorNames, actors[].actorName, toActor). op acquire takes targets for seconds (default 300, at most 3600; the caller's own lease on the same targets is renewed), release ends the caller's lease id (all of them without id), list shows every lease. A caller held to paths leases folders and assets only, never an actor label, which names actors in every level; it is shown its own leases whole and another caller's only by the targets inside its paths or a folder above them, with no holder or note, so a lease wholly outside its paths is not listed or counted. ${AGENTS} In memory only.`,
    whenToUse: ['Several agents work in one editor and one must keep others off a folder, asset or actor while it works.'],
    whenNotToUse: ['One agent alone: nothing to keep apart.'],
    inputProps: {
      op: { type: 'string', enum: ['acquire', 'release', 'list'], description: 'Default list.' },
      targets: { type: 'array', items: { type: 'string', maxLength: 1024 }, description: 'acquire: folders and assets (/Game/...), actors as actor:<label or name>.' },
      seconds: { type: 'number', minimum: 1, maximum: 3600, description: 'acquire: how long the lease lasts (default 300).' },
      note: { type: 'string', maxLength: 256, description: 'acquire: what the lease is for, shown to whoever it refuses unless that caller is held to paths.' },
      id: { type: 'string', maxLength: 64, description: 'release: the lease to end; omitted, all of the caller\'s.' },
    },
    required: [],
    outputProps: { caller: { type: 'string' }, lease: ROW, leases: ROWS, conflicts: { ...ROWS, description: 'acquire refused: the other callers\' leases in the way.' }, released: { type: 'integer' } },
    outputRequired: ['caller'],
    effect: 'write',
    dispatchAction: 'lease',
    exampleInput: { action: 'lease', op: 'acquire', targets: ['/Game/Maps/Hub', 'actor:Gate_Main'], seconds: 600, note: 'relighting the hub' },
    exampleOutput: { success: true, message: 'Lease 4kT2 on 2 target(s) for 600 s: other callers\' writes naming them are refused (LEASE_HELD).', caller: 'agent-lighting', lease: { id: '4kT2', holder: 'agent-lighting', targets: ['/Game/Maps/Hub', 'actor:Gate_Main'], note: 'relighting the hub', secondsLeft: 600 } },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'agent_changes', domain: DOM, family: FAM, editorStates: ['edit'],
    topics: ['what did each agent change', 'agent attribution', 'who changed this', 'multi agent changes'],
    summary: `What each agent changed this session: objects it modified (the first 25 named), actors it spawned and deleted, and its branches. Followed from every modification of level or asset content inside a caller's request. ${AGENTS} Read only.`,
    whenToUse: ['Seeing which agent changed what before rolling one back or merging a branch.'],
    whenNotToUse: ['The change history of the level by time: use inspect changes.'],
    inputProps: {},
    required: [],
    outputProps: { agents: { ...ROWS, description: 'Per agent: agent, objectsModified, actorsSpawned, actorsDeleted, branches, objects.' } },
    outputRequired: ['agents'],
    effect: 'read',
    dispatchAction: 'agent_changes',
    exampleInput: { action: 'agent_changes' },
    exampleOutput: { success: true, message: '2 agent(s) changed content this session.', agents: [{ agent: 'agent-lighting', objectsModified: 6, actorsSpawned: 2, actorsDeleted: 0, branches: [], objects: ['/Game/Maps/Hub.Hub:PersistentLevel.Sun.LightComponent0'] }] },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'rollback_agent', domain: DOM, family: FAM, editorStates: ['edit'],
    topics: ['undo one agent', 'roll back an agent', 'revert what an agent did', 'selective undo'],
    summary: `Undo one agent's changes alone (the caller's, or agent's), newest first, as one undo step: actors it spawned are removed, objects it modified get back their editable properties' values from before its first modification, actors it deleted are pasted back. An object another caller (or the user) modified since is left as it is and listed under conflicts, unless force. Changes made in a shelved branch are not on the level (discard the branch). Objects other than actors it created (new assets, graph nodes) are not removed. ${AGENTS}`,
    whenToUse: ['One agent went wrong and its work must go without undoing other agents\' or the user\'s later work.'],
    whenNotToUse: ['Undoing the last steps whoever made them: use control_editor undo.', 'Rolling back to a restore point: use control_editor restore_point.'],
    inputProps: {
      agent: { type: 'string', maxLength: 256, description: 'The agent to roll back (as agent_changes names it); omitted, the caller. A caller held to content paths rolls back only its own work (PATH_NOT_PERMITTED for another agent).' },
      force: { type: 'boolean', description: 'Also roll back objects someone else modified since (their later change is lost).' },
    },
    required: [],
    outputProps: { agent: { type: 'string' }, undone: { type: 'integer' }, conflicts: { ...ROWS, description: 'Objects left: object, modifiedSinceBy.' } },
    outputRequired: ['undone'],
    effect: 'destructive',
    dispatchAction: 'rollback_agent',
    exampleInput: { action: 'rollback_agent', agent: 'agent-props' },
    exampleOutput: { success: true, message: 'Undid 9 change(s) of agent-props as one undo step; 1 object(s) another caller modified since were left (force rolls them back too).', agent: 'agent-props', undone: 9, conflicts: [{ object: '/Game/Maps/Hub.Hub:PersistentLevel.Table_2', modifiedSinceBy: 'agent-lighting' }] },
  }),
  buildCoreRecord({
    parentTool: PT, action: 'branch', domain: DOM, family: FAM, editorStates: ['edit'],
    topics: ['speculative edit', 'try a change and set it aside', 'branch and merge', 'shelve changes', 'merge agent work'],
    summary: `An agent's run of changes set aside and merged back later. begin opens a branch (the caller's changes from then on are its own); shelve turns them into operations of a replicated scene graph (actors it spawned and deleted, properties it set, attachments it changed), takes them off the level, and keeps them on disk under Saved/EngineWire/Branches, a file per actor named by its GUID, so a branch outlives the editor. merge joins that graph with the level's: each level write since shelving enters as an operation stamped when it was written, a property both wrote keeps the later write (or prefer's side) and is listed under conflicts, an actor is kept when anyone modified it since even if the branch deleted it (an edit wins over a delete), and an attachment move that would put an actor under its own child is skipped. Branches merged in any order leave the level the same. discard drops a shelved branch. ${AGENTS}`,
    whenToUse: ['An agent tries a change it may not keep while others keep working.', 'Two agents\' edits to one level are combined property by property.'],
    whenNotToUse: ['Version control of files: use source control.'],
    inputProps: {
      op: { type: 'string', enum: ['begin', 'shelve', 'merge', 'discard'] },
      name: { type: 'string', maxLength: 128, description: 'The branch.' },
      prefer: { type: 'string', enum: ['later', 'branch', 'level'], description: 'merge: which value a property both wrote keeps (default later: the later write).' },
    },
    required: ['op', 'name'],
    outputProps: { branch: { type: 'string' }, agent: { type: 'string' }, objects: { type: 'integer' }, actors: { type: 'integer' }, operations: { type: 'integer', description: 'shelve and merge: the branch\'s graph operations.' }, propertiesSet: { type: 'integer' }, actorsRestored: { type: 'integer' }, actorsRemoved: { type: 'integer' }, conflicts: { ...ROWS, description: 'merge: node, property, branch, level, kept, writtenSinceBy.' } },
    outputRequired: ['branch'],
    effect: 'write',
    dispatchAction: 'branch',
    exampleInput: { action: 'branch', op: 'merge', name: 'warmer-lights' },
    exampleOutput: { success: true, message: 'Merged warmer-lights: 5 propert(ies) set; 1 propert(ies) both wrote, each kept the later-written value.', branch: 'warmer-lights', operations: 7, propertiesSet: 5, actorsRestored: 0, actorsRemoved: 0, conflicts: [{ node: 'actor:6F1C2D3E-0A4B-4C5D-8E9F-102132435465', property: 'LightComponent0|Intensity', branch: '12.000000', level: '8.000000', kept: 'level', writtenSinceBy: 'agent-mood' }] },
  }),
];
