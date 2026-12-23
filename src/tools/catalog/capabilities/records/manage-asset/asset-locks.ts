// Asset lock records (3 actions): verify_asset_locks, acquire_asset_locks and release_asset_locks, answered by the
// EngineWireInfra pack (plugins/EngineWire/Source/EngineWireInfra/Private/Locks/) through the editor's source control provider.

import type { JsonObject } from '../../model.js';
import type { RecordSpec } from './builder.js';
import { ASKING_WRITE_POLICY, arr, arrObj, bool, ex, MEDIUM, r, READ, READ_POLICY, str, WRITE } from './builder.js';
import { schema } from '../shared/record-presets.js';

const CLASSES = 'held (held here: checked out, locked, or marked for add or delete), lockable, new (not on the server yet: nobody else has it), locked_by_other, not_at_head (the server has a newer revision), other_branch (checked out or changed on another branch), conflicted, unlockable (the provider takes no locks, as Git) or unknown';
const INPUT = schema({
  assetPaths: arr('The assets the edit touches, by path.'),
  assetPath: str('One asset, in place of assetPaths.'),
  actors: arr('Actors of the editor level the edit touches, by label or name: each actor\'s own file where the level saves one file per actor (World Partition), else the map holding it; for a delete also the file of every actor pointing at it (an attached child, a target), saved again when the pointer is cleared.'),
  actorName: str('One actor, in place of actors.'),
  operation: { type: 'string', enum: ['edit', 'rename', 'delete'], description: 'What the edit does (default edit). rename and delete also take every package that references the asset, which the editor saves again with its references rewritten, and through a redirector, the redirector\'s referencers.' },
  requireLocks: bool('Count files the provider cannot lock, or did not report, as blocking (default true); false lets them through, noted unprotected.'),
}, [], ['assetPaths', 'assetPath', 'actors', 'actorName']);
const REPORT: JsonObject = {
  verdict: { type: 'string', enum: ['free', 'blocked'], description: 'free: no file the edit saves is held by another, behind the server, conflicted or changed on another branch.' },
  provider: str('The source control provider (Perforce, Subversion, Git...).'),
  operation: str('The operation judged.'),
  requireLocks: bool('Whether files that cannot be locked block.'),
  files: arrObj(`Each file the edit saves: file, package, why (the asset, a referencer saved again, a redirector, an actor's own file, the map holding an actor), class (${CLASSES}), detail, who (the user holding it), and with Perforce fileType and exclusive.`),
  blockers: arrObj('The files that stop the edit, as in files.'),
  notes: arrObj('Worth knowing: not_exclusive (Perforce types without +l: another user can check the file out too), unprotected, new_files; check, count, text, at.'),
  counts: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'Files by class.' },
  fileTypesUnread: str('Perforce only: why the file types were not read (no p4 command line on the PATH, it failed, or the server did not answer within 20 s a command; p4 runs off the editor\'s main thread).'),
};
const REFUSALS = 'Refused with INVALID_ARGUMENT, ASSET_NOT_FOUND (no such asset or actor), PATH_NOT_PERMITTED (the edit also saves a file outside the paths the caller may change) or SOURCE_CONTROL_DISABLED.';

export const ASSET_LOCK_RECORDS: readonly RecordSpec[] = [
  r('verify_asset_locks', 'asset', `Check whether an edit can be made without losing anyone's work, changing nothing. Unreal assets are binary and cannot be merged, so an edit is safe only when every file it saves is held here and at the server's head revision. The files are the edit's closure: the assets, for a rename or a delete also every package referencing them (saved again with the references rewritten; through redirectors, theirs too), and for actors the actor's own file in a level saving one file per actor (World Partition), else the whole map; for an actor delete also the file of every actor pointing at it or its components, which the delete saves again with the pointer cleared. Each file's state is read from the editor's source control provider in one batched status update and classed: ${CLASSES}. With Perforce each file's type is read too (p4 fstat, and the typemap for files not on the server), and types without +l are noted, since a checkout of them does not keep others out. ${REFUSALS}`,
    INPUT,
    schema(REPORT, ['verdict', 'files']),
    READ, READ_POLICY, MEDIUM,
    {
      topics: ['who has this asset checked out', 'asset locks', 'exclusive checkout', 'is the map locked', 'safe to rename asset', 'perforce typemap +l', 'one file per actor lock', 'binary asset conflict'],
      whenToUse: ['Before editing, renaming or deleting assets in a team project: is anything held by someone else, or out of date.'],
      whenNotToUse: ['Taking the files (acquire_asset_locks); one file\'s raw state (get_source_control_state).'],
      examples: [ex('Can the crate be renamed', { assetPath: '/Game/Props/SM_Crate', operation: 'rename' }, { verdict: 'blocked', provider: 'Perforce', files: [{ file: 'D:\\Proj\\Content\\Maps\\Dock.umap', package: '/Game/Maps/Dock', why: 'references /Game/Props/SM_Crate, saved again', class: 'locked_by_other', who: 'dana' }] })],
    }
  ),
  r('acquire_asset_locks', 'asset', `Take every file an edit saves, all or none (two-phase). First the closure is read as verify_asset_locks reads it; when any file is blocked (held by another, behind the server, conflicted, changed on another branch, and with requireLocks unlockable or unreported), nothing is taken and the reply is LOCKS_BLOCKED with the blockers. Otherwise every lockable file is checked out in one batch and read back; if the provider did not give every one (another user took one in between), those this call checked out are reverted and the reply is LOCK_ACQUIRE_FAILED with failed and rolledBack, leaving the files as they were. Files already held, and new files, are not touched. ${REFUSALS}`,
    INPUT,
    schema({ ...REPORT, acquired: arr('The files this call checked out.'), failed: arr('LOCK_ACQUIRE_FAILED: the files the provider did not give.'), rolledBack: arr('LOCK_ACQUIRE_FAILED: the files handed back.') }, ['verdict', 'files', 'acquired']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    {
      topics: ['lock assets before editing', 'lock every file a rename touches', 'exclusive lock map', 'all or nothing checkout', 'lock actor files'],
      whenToUse: ['Before an edit, rename or delete in a team project: hold every file it will save so nobody else changes them meanwhile.'],
      whenNotToUse: ['Only checking (verify_asset_locks); checking out a known list regardless of the others (source_control checkout).'],
      examples: [ex('Lock what a rename saves', { assetPath: '/Game/Props/SM_Crate', operation: 'rename' }, { verdict: 'free', files: [{ file: 'D:\\Proj\\Content\\Maps\\Dock.umap', package: '/Game/Maps/Dock', why: 'references /Game/Props/SM_Crate, saved again', class: 'held' }], acquired: ['D:\\Proj\\Content\\Props\\SM_Crate.uasset', 'D:\\Proj\\Content\\Maps\\Dock.umap'] })],
    }
  ),
  r('release_asset_locks', 'asset', `Give back the files of an edit that are held here and unchanged (reverting them, which releases the checkout or lock); held files with changes, on disk or still unsaved in the editor, are kept held (kept), since reverting them would throw the changes away: submit them (source_control submit). A file still held after the revert is listed in stillHeld and the reply is RELEASE_FAILED. ${REFUSALS}`,
    INPUT,
    schema({ ...REPORT, released: arr('The files given back.'), kept: arr('Held files with changes (on disk or unsaved in the editor), kept held.'), stillHeld: arr('Files the provider did not release.') }, ['released', 'kept']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    {
      topics: ['unlock assets', 'release checkout', 'give back locks', 'revert unchanged files'],
      whenToUse: ['An edit was dropped or finished without changes to some files: let others take them.'],
      whenNotToUse: ['Submitting the changes (source_control submit).'],
      examples: [ex('Release a dropped rename', { assetPath: '/Game/Props/SM_Crate', operation: 'rename' }, { released: ['D:\\Proj\\Content\\Maps\\Dock.umap'], kept: [] })],
    }
  ),
];
