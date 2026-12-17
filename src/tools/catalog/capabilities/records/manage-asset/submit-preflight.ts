// Submit preflight record (1 action): preflight_submit, answered by the EngineWireInfra pack
// (plugins/EngineWire/Source/EngineWireInfra/Private/Preflight/) with rule set Resources/Rules/submit.dl.

import type { RecordSpec } from './builder.js';
import { arr, arrObj, ex, num, r, READ, READ_POLICY, str } from './builder.js';
import { schema } from '../shared/record-presets.js';

const CONFLICTS = 'locked_by_other (another user holds a file of the change), not_at_head (the server has a newer revision of one: binary, so the submit overwrites it), conflicted, other_branch, unsaved (the editor holds changes the file does not), missing_dependency (a submitted file refers to a package only this copy has, left out), map_left_out (an actor\'s own file submitted without its new map), deleted_while_referenced (the change deletes a package the server\'s head of another file still refers to: a rename\'s fixed referencer left out, or another user\'s newer revision using it), submits_reference_to_deleted, broken_reference (refers to a package neither here nor on the server)';
const WARNINGS = 'fix_left_out (a referencer whose copy here is already fixed, to add to the change), edited_unlocked, orphaned_actor (a deleted map\'s actor file stays), head_unread (a head revision the rules need and did not read, with why: no svn command line, the server\'s refusal, not fetched within budget, or past the cap; detail says what it leaves unjudged), unreported (a file the provider gave no state for), affects_held (a file in the blast radius another user holds)';
const CODES = 'INVALID_ARGUMENT (a root that is not a content path, or a named package outside paths), ASSET_NOT_FOUND (a named package with no file under paths, here or on the server), SOURCE_CONTROL_DISABLED, SOURCE_CONTROL_UNAVAILABLE (the provider gave no state for any package file under paths, or was turned off or replaced during the call) or RULES_FAILED (the rule set did not run)';

export const SUBMIT_PREFLIGHT_RECORDS: readonly RecordSpec[] = [
  r('preflight_submit', 'asset', `Judge a change before it is submitted, changing nothing: would it overwrite another's work or leave the server's head broken. The change is every package file under paths marked for add or delete, checked out or changed here (or the packages named), read from the editor's source control provider with every other package file there, each classed as verify_asset_locks classes them; the states come from one asynchronous status pass of the roots' folders (a file it leaves without a state is asked about once more, by name). A package kept in a file of its own beside a World Partition or one-file-per-actor map (under <mount>/__ExternalActors__ or __ExternalObjects__) is its map's: each root's two mirror folders are read with the root, and such a file lies under paths when its map does. A caller held to paths judges only its own: paths default to its prefixes, and packages, references and counts outside them are left out (an actor's own file counts as its map's). The facts are each package's references (the asset registry's, for the copy here), and, for every package whose head the rules need (not the copy here: changed here or behind the server; a file the change deletes needs none, and nothing to submit needs none), its head revision fetched from the server and its import table and soft package references read off the file, so another user's newer revision counts; an actor's own file is tied to its map (actorOf). Heads that can change the verdict are fetched first (while the change deletes a package, those of the files outside it, which may still refer to what is deleted; else the change's own), at most 200 a call, until budgetSeconds from the call: Subversion's through svn export -r HEAD, the others through the provider's history (updated asynchronously) and its revision fetch, each download on a worker thread, so the editor never waits for one; the call answers when they are in or the time is up, without waiting for a download still running. A Datalog rule set builds the head after the submit (the change's files as they are here, every other as the server has it) and reports as a conflict each reference the submit breaks that was whole before (a break already on the server does not block) and each file of the change held, changed or behind elsewhere: ${CONFLICTS}. Warnings: ${WARNINGS}. The blast radius is every package whose head refers, at any depth, to a file of the change. A file the provider gave no state for, or the unread head of a file outside a change that deletes a package, is not judged: the verdict is then unchecked, never clean (blocked still wins). Any other unread head cannot hide a conflict and is only warned: one of the change's own can at most make a break the server's head already has look new (a block the full reading might not give), another's leaves only the blast radius short. Refused with ${CODES}.`,
    schema({
      paths: arr('Content roots judged (default ["/Game"], or a caller\'s own prefixes when it is held to paths): the change is taken from them and from the folders where their maps keep their actors\' own files, and references into them are judged.'),
      path: str('One root, in place of paths.'),
      packages: arr('Judge these packages as the change (a changelist), in place of every pending file; each lies under paths, an actor\'s own file through its map (one outside is INVALID_ARGUMENT), and one with nothing to submit is listed in unchanged.'),
      package: str('One package, in place of packages.'),
      budgetSeconds: { type: 'number', minimum: 0, maximum: 120, default: 20, description: 'Seconds from the call until which head revisions are fetched (0-120, default 20); a head not fetched by then is unread (head_unread, why "not fetched within budget"), and the verdict is unchecked when it is a file outside a change that deletes a package. The status pass is not cut short by it.' },
    }),
    schema({
      verdict: { type: 'string', enum: ['clean', 'blocked', 'unchecked'], description: 'blocked: at least one conflict. unchecked: no conflict, but part of the change was not judged (an unreported file, or a head_unread of a file outside a change that deletes a package).' },
      provider: str('The source control provider.'),
      change: arrObj('The change: package, op (add, edit, delete), class (as verify_asset_locks), file, actorOf (the map of an actor\'s own file).'),
      conflicts: arrObj(`What stops the submit: kind (${CONFLICTS}), package, other (the package referred to), who, detail.`),
      warnings: arrObj(`Worth knowing: kind (${WARNINGS}), package, other, who, detail, why (head_unread: why its head was not read). At most 200 head_unread entries are listed; headsUnread counts them all.`),
      blastRadius: arr('The packages the change can affect (first 200).'),
      blastRadiusCount: num('How many there are.'),
      unchanged: arr('Named packages with nothing to submit.'),
      packagesJudged: num('Package files read under the roots.'),
      headsDiffering: num('Packages whose head is not the copy here.'),
      headsRead: num('Of those, the head revisions read from the server.'),
      headsUnread: num('Head revisions the rules need and did not read (each a head_unread warning).'),
      budgetSeconds: num('The budget the heads were fetched under.'),
      secondsSpent: num('Wall time the call took, in seconds.'),
    }, ['verdict', 'change', 'conflicts']),
    { ...READ, longRunning: true }, READ_POLICY, { latency: 'long-running', resources: 'medium' },
    {
      topics: ['before submit', 'pre-submit check', 'can I check in', 'will this break the build', 'changelist check', 'missing asset in changelist', 'one file per actor submit', 'blast radius of a change', 'perforce submit conflict', 'svn commit check'],
      whenToUse: ['Before submitting or committing assets in a team project: is anything in the change held or changed by someone else, and does the change carry everything it needs.'],
      whenNotToUse: ['Taking locks before an edit (acquire_asset_locks); a file\'s raw state (get_source_control_state); the project\'s own broken references regardless of a change (audit_project).'],
      examples: [ex('Check the change before committing', { paths: ['/Game/Props'] }, { verdict: 'blocked', provider: 'Subversion', change: [{ package: '/Game/Props/M_Crate', op: 'edit', class: 'held' }], conflicts: [{ kind: 'missing_dependency', package: '/Game/Props/M_Crate', other: '/Game/Props/T_Crate_N', detail: 'it refers to a package this copy has and the server does not, left out of the change' }] })],
    }
  ),
];
