// Interchange cleanup records: audit_import judges what an import left wrong in meshes, textures and names, and
// clean_import fixes it in place, proved by auditing again.

import type { RecordSpec } from './builder.js';
import { ASKING_WRITE_POLICY, arr, bool, ex, MEDIUM, num, READ, READ_POLICY, r, str, WRITE } from './builder.js';
import { schema } from '../shared/record-presets.js';

const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const SCOPE = {
  paths: arr('Assets to judge, such as /Game/Imports/Chair.'),
  folder: str('A content folder whose assets are judged, sub-folders included, such as /Game/Imports.'),
  maxAssets: num('Most assets judged (1 to 5000, default 500); more is refused.'),
  minSizeCm: num('A mesh smaller than this across was likely authored in metres (default 1).'),
  maxSizeCm: num('A mesh larger than this across was likely read 100 times too large (default 100000).'),
  maxTextureSize: num('The largest texture size the project wants (default 4096).'),
  naniteTriangles: num('A mesh with more triangles than this should be Nanite (default 100000).'),
  staticLighting: bool('Judge lightmap UVs (default the project\'s r.AllowStaticLighting).'),
  naming: bool('Judge names by the class prefixes SM_, SK_, SKEL_, PHYS_, T_, M_, MI_, MF_, A_, S_, BP_ (default true).'),
  maxFindings: num('Most findings listed (1 to 2000, default 200); the counts cover all.'),
};
const RULES = 'orientation (faces wound against their neighbours, closed parts inside out), non_manifold (edges of three or more faces; fix in the source), degenerate (faces with no area kept by the build), units (a size in the wrong unit: x100 for metres, x0.01 for centimetres read as metres), pivot (the pivot off the mesh), uvs (no UV channel), lightmap (no lightmap UVs of their own, where static lighting is allowed), collision (no simple collision), materials (slots with no material), nanite (a dense mesh without Nanite), texture_settings (a normal map or mask read as colour, by its name\'s suffix: _N, _Normal; _ORM, _R, _M, _AO, _Rough, _Height...), texture_size (not a power of two; past maxTextureSize), duplicate (single-image textures with matching pixels and settings) and naming';
const REPORT = {
  verdict: str('pass, or fail while any error stands.'),
  assets: num('Assets judged.'), errors: num('Errors (they fail the audit).'), warnings: num('Warnings.'), fixable: num('Findings clean_import can fix.'),
  rules: { ...BOUNDARY, description: 'Per rule: {errors, warnings, fixable}.' },
  findings: { type: 'array', items: { ...BOUNDARY, description: '{asset, rule, severity, fixable, detail}.' }, description: 'The findings, at most maxFindings.' },
} as const;

export const IMPORT_CLEANUP_RECORDS: readonly RecordSpec[] = [
  r('audit_import', 'asset', `Judge imported assets for what the import left wrong, writing nothing. Static meshes from their source triangles and build settings, textures from their settings and source picture, every asset by its class's naming prefix. Rules: ${RULES}. Errors: orientation, units, uvs, lightmap, collision, texture_settings; the rest are warnings. Refused: INVALID_ARGUMENT (no paths or folder, more than maxAssets), NO_ASSETS (a folder with none), ASSET_NOT_FOUND, SECURITY_VIOLATION.`,
    schema(SCOPE, []),
    schema({ success: bool('Operation succeeded.'), ...REPORT }, ['success']),
    READ, READ_POLICY, MEDIUM,
    { topics: ['check imported assets', 'imported mesh problems', 'fbx import wrong scale', 'mesh imported in meters', 'normal map looks wrong', 'interchange cleanup', 'import audit', 'pivot is off'],
      whenToUse: ['Assets just imported (FBX, OBJ, glTF, Datasmith, a marketplace pack) should be checked before use: scale, pivot, winding, UVs, collision, texture settings, names.'],
      whenNotToUse: ['Fixing them: clean_import.', 'One mesh\'s geometry in detail: inspect check_mesh.', 'References across the project: audit_project.'],
      examples: [ex('Audit an import folder', { folder: '/Game/Imports' }, { success: true, verdict: 'fail', errors: 4 })] }
  ),
  r('clean_import', 'asset', 'Fix what an import left wrong and prove it: audit_import, then each fixable finding of the rules in fix fixed on its own asset. Faces reoriented so each part is wound one way and closed parts face out; scaled x100 or x0.01 into range; the pivot moved to the bottom centre (simple collision moves with the mesh); box-mapped UVs into a new channel 0; lightmap UVs generated into their own channel; a convex hull of at most 32 vertices for simple collision; degenerate faces removed by the build; Nanite on; normal maps compressed as normal maps and masks linear; textures capped at maxTextureSize; names given their class prefix, references followed; with duplicate in fix, only clean, unreferenced duplicates of a saved texture are deleted; a referenced or unsaved duplicate is retained and reported. Saved (save, default true), then audited again: proof, and preserved (every mesh\'s surface area unchanged but for the scale applied). Verdict pass when the proof has no error left and every surface was kept. Default fix: every fixable rule but duplicate. Refused: as audit_import, and ENGINE_CONTENT.',
    schema({
      ...SCOPE,
      fix: arr('Rules to fix: orientation, degenerate, units, pivot, uvs, lightmap, collision, nanite, texture_settings, texture_size, naming, duplicate (default all but duplicate, which deletes assets and needs Destructive scope as well as Write: SCOPE_NOT_GRANTED otherwise, before anything changes).'),
      save: bool('Save the assets changed (default true).'),
    }, []),
    schema({
      success: bool('Operation succeeded.'),
      verdict: str('pass when the proof has no error and every mesh surface was kept, else fail.'),
      before: { ...BOUNDARY, description: 'The audit before, counts only.' },
      proof: { ...BOUNDARY, description: 'The audit after, with preserved {checked, failed}.' },
      changed: { type: 'array', items: { ...BOUNDARY, description: '{asset, fixed, changes}.' }, description: 'Each asset changed: the rules fixed and what was done.' },
      renamed: { type: 'array', items: { ...BOUNDARY, description: '{from, to}.' }, description: 'Assets renamed.' },
      removed: arr('Unreferenced duplicate textures deleted after verifying the retained copy.'),
      saved: bool('The changes were saved.'),
    }, ['success']),
    WRITE, ASKING_WRITE_POLICY, MEDIUM,
    { topics: ['fix imported assets', 'clean up import', 'fix mesh scale', 'fix pivot', 'fix normal map settings', 'generate lightmap uvs for import', 'add collision to imported mesh', 'rename imported assets', 'interchange cleanup'],
      whenToUse: ['Imported assets should be made ready to use: scale, pivot, winding, UVs, lightmaps, collision, texture settings and names fixed in one pass, with proof.'],
      whenNotToUse: ['Only checking: audit_import.', 'One collision shape by hand: set_mesh_collision.', 'Edges of three faces or holes: fix in the source; manage_geometry edits dynamic meshes.'],
      examples: [ex('Clean an import folder', { folder: '/Game/Imports' }, { success: true, verdict: 'pass' }),
        ex('Only fix scale and pivot, unsaved', { paths: ['/Game/Imports/Chair'], fix: ['units', 'pivot'], save: false }, { success: true })] }
  ),
];
