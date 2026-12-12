/**
 * Refusals the audio compilers' records share, worded as their handlers answer them.
 * Native Domains/Audio (McpAudioResolve: McpAudioEditorWorldOrReply, McpAudioOwnLevelOrReply; Outputs/McpAudioOutputs).
 */

/** McpAudioEditorWorldOrReply: the editor world an action reads. */
export const NO_WORLD = 'With no editor world it answers NO_WORLD (NO_EDITOR when no editor runs).';

/** McpAudioOwnLevelOrReply: the editor world and every level of it, which the action reads and places its actors in. */
export const OWN_LEVELS = 'With no editor world it answers NO_WORLD (NO_EDITOR when no editor runs), and with a level of the world outside the caller\'s paths PATH_NOT_PERMITTED.';

/** McpAudioOutputs FOutputs Check and Take (McpCheckOwnOutputPath, McpCreatePackageForNewAsset): where an output goes. */
export const OUTPUT_PATH = 'An output path in engine content (ENGINE_CONTENT), outside the caller\'s paths (PATH_NOT_PERMITTED), with a name the engine cannot take (INVALID_PATH) or holding another kind of asset (ASSET_EXISTS) is refused before anything is written; a package or an asset that cannot be made is PACKAGE_ERROR or CREATE_FAILED.';
