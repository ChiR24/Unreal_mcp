/**
 * Storefront shot records: compile_store_shots chooses and draws a set of storefront screenshots by submodular
 * maximisation, audit_store_shots holds a set of images to a store's spec (plugin Domains/Inspect/Store).
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const D = 'inspect';
const F = 'look';

const SPEC = {
  minWidth: { type: 'integer', minimum: 1, maximum: 16384, description: 'Least width in pixels (default 1920).' },
  minHeight: { type: 'integer', minimum: 1, maximum: 16384, description: 'Least height in pixels (default 1080).' },
  aspect: { type: 'number', minimum: 0.1, maximum: 10, description: 'Width over height every image must have (default 16/9).' },
  aspectTolerance: { type: 'number', minimum: 0, maximum: 1, description: 'Relative tolerance on the aspect (default 0.01).' },
  minCount: { type: 'integer', minimum: 0, maximum: 100, description: 'Fewest images in the set (default 5, or maxCount when that is given and lower).' },
  maxCount: { type: 'integer', minimum: 0, maximum: 100, description: 'Most images in the set (default 20, or minCount when that is given and higher).' },
  maxBytes: { type: 'integer', minimum: 1, maximum: 9007199254740992, description: 'Largest file in bytes (default 10485760).' },
  formats: { type: 'array', items: { type: 'string' }, description: 'File extensions allowed (default png, jpg, jpeg).' },
  minLuma: { type: 'number', minimum: 0, maximum: 1, description: 'Least mean display luma (default 0.08: darker is too dark to read; or maxLuma when that is given and lower).' },
  maxLuma: { type: 'number', minimum: 0, maximum: 1, description: 'Most mean display luma (default 0.9, or minLuma when that is given and higher).' },
  maxClipped: { type: 'number', minimum: 0, maximum: 1, description: 'Largest share of pixels crushed to black or blown to white (default 0.25).' },
  minContrast: { type: 'number', minimum: 0, maximum: 1, description: 'Least spread (standard deviation) of display luma (default 0.05: below is a flat frame).' },
  duplicateFlip: { type: 'number', minimum: 0, maximum: 1, description: 'Mean LDR-FLIP, compared at 480x270 (a pair with an image smaller than that at the size the two share), at or below which two images are the same shot (default 0.08).' },
} as const;

const AUDIT_OUTPUT = {
  type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true,
  description: 'The spec audit: verdict (pass or fail), count, images [{file, format, bytes, width, height, meanLuma, contrast, clipped, grade}], findings [{file, kind (format, file_size, unreadable, resolution, aspect, too_dark, too_bright, clipped, flat, count, duplicate, not_compared), detail}], duplicates [{a, b, flip}], closestPairFlip, spec.',
} as const;

export const STORE_SHOT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'inspect', action: 'compile_store_shots', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Choose and draw a set of storefront screenshots that show what matters in the level. Candidate views stand in rings round each subject and round the group (three distances from the one that just fits it, three heights, twelve headings), kept where a sphere of clearanceCm is clear of everything. Each view is scored for each subject: zero out of frame, else the share of nine sight lines to it that are clear, times its size against a readable one (a quarter of the frame tall), times how near the centre it sits, times the share of the frame not filled by a wall or prop close to the camera. count views are chosen to maximise a monotone submodular objective, the weighted probabilistic coverage of the subjects (a subject seen well twice is covered more, with diminishing return) plus diversity times a facility-location term over the candidates (the set should stand for every way of seeing the level, not five takes of one view) plus quality times each chosen frame\'s exposure grade (mean display luma near mid grey, spread, nothing crushed or blown). The lazy greedy (Nemhauser, Wolsey and Fisher 1978; Minoux 1978) is within 1 - 1/e of the best set, and solver.certifiedRatio is the bound on this instance (Leskovec et al. 2007: the set\'s value against its value plus the count largest gains left), usually far nearer 1. A frame is drawn for its grade (previewWidth pixels wide) only when its view reaches the top of the lazy queue, so few are drawn. The chosen views are drawn at width x height (each a multiple of 8) as a look is, settled, to <outputDir>/<name>_NN.png with <name>.json holding every pose, and the files are audited against the store spec (as audit_store_shots). dryRun chooses without drawing the final frames. Refused: ACTOR_NOT_FOUND (missing lists them), NO_VIEW (no candidate shows a subject), NAME_TAKEN (shots of that name are there: replace true), RENDERING_UNAVAILABLE, CAPTURE_FAILED (the files of the new set are taken away and an earlier set of the name stays), INVALID_ARGUMENT, SECURITY_VIOLATION (outputDir outside the project), NO_WORLD.',
    topics: ['store screenshots', 'storefront images', 'steam screenshots', 'marketing shots', 'best camera views', 'viewpoint selection', 'key art views', 'promotional screenshots'],
    whenToUse: ['A store page, press kit or showcase needs a set of screenshots that between them show the level\'s subjects well and do not repeat each other.'],
    whenNotToUse: ['One framed shot of one or two actors (use manage_sequence frame_shot).', 'A kept reference image to compare against later (use capture_look).'],
    inputProps: {
      name: { type: 'string', maxLength: 64, description: 'The set\'s name, the stem of its files: letters, digits, _ and -.' },
      subjects: { type: 'array', maxItems: 32, items: { type: 'string' }, description: 'What the shots should show: actor labels or names.' },
      weights: { type: 'array', maxItems: 32, items: { type: 'number', minimum: 0.001, maximum: 100 }, description: 'How much each of subjects matters, in its order (default 1 each).' },
      tag: { type: 'string', description: 'Every actor with this tag is a subject too (weight 1).' },
      count: { type: 'integer', minimum: 1, maximum: 20, description: 'Shots to choose (default 5). Not held to the spec\'s minCount and maxCount: a count outside them is drawn, and the audit reports it as a count finding.' },
      width: { type: 'integer', minimum: 320, maximum: 3840, description: 'Shot width in pixels, a multiple of 8 (default 1920).' },
      height: { type: 'integer', minimum: 180, maximum: 2160, description: 'Shot height in pixels, a multiple of 8 (default 1080).' },
      fov: { type: 'number', minimum: 10, maximum: 120, description: 'Horizontal field of view in degrees (default 60).' },
      clearanceCm: { type: 'number', minimum: 0, maximum: 500, description: 'How far a camera keeps from anything (default 30).' },
      diversity: { type: 'number', minimum: 0, maximum: 10, description: 'Weight of the facility-location term that spreads the set (default 0.25; 0: coverage alone).' },
      quality: { type: 'number', minimum: 0, maximum: 10, description: 'Weight of each frame\'s exposure grade (default 0.15; 0 draws no preview).' },
      previewWidth: { type: 'integer', minimum: 0, maximum: 512, description: 'Width of the frames drawn for the grade, 64-512 (default 128); 0 for no grade.' },
      outputDir: { type: 'string', description: 'Project folder for the shots (default Saved/EngineWire/StoreShots/<name>).' },
      replace: { type: 'boolean', description: 'Draw shots of this name again, deleting the earlier ones (default false: NAME_TAKEN).' },
      dryRun: { type: 'boolean', description: 'Choose the views without drawing the final shots or writing files.' },
      ...SPEC,
    },
    required: ['name'],
    effect: 'write',
    behavior: { longRunning: true },
    costLatency: 'long-running',
    exampleInput: { action: 'compile_store_shots', name: 'Arena_Store', tag: 'Hero', count: 5 },
    exampleOutput: { success: true, message: 'Drew 5 storefront shots of 4 subjects from 312 views: objective 1.104, at least 93% of the best 5 (bound 1.187); store spec met.', name: 'Arena_Store', shots: [{ index: 1, file: 'C:/Projects/MyGame/Saved/EngineWire/StoreShots/Arena_Store/Arena_Store_01.png', aimedAt: 'the group', gain: 0.41, grade: 0.82, shows: [{ subject: 'Hero', q: 0.73 }] }], solver: { value: 1.104, bound: 1.187, certifiedRatio: 0.93, guarantee: 0.632, candidates: 312, evaluations: 61, graded: 9 }, audit: { verdict: 'pass', count: 5, findings: [] } },
    outputProps: {
      name: { type: 'string', description: 'The set.' },
      shots: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'The chosen views in the order the greedy took them: index, location, rotation, fov, aimedAt (a subject or the group), gain (its marginal gain), grade (its frame\'s exposure grade, when drawn), shows [{subject, q}], file and settled (when drawn).' },
      subjects: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each subject: weight and covered (1 - the product of (1 - q) over the shots).' },
      solver: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'method, value (the objective), bound (no set of count views does better), certifiedRatio (value / bound), guarantee (1 - 1/e), candidates, rejected, evaluations (marginal gains computed), graded (frames drawn for the grade), diversity, quality.' },
      width: { type: 'number', description: 'Shot width.' },
      height: { type: 'number', description: 'Shot height.' },
      dryRun: { type: 'boolean', description: 'Nothing drawn or written.' },
      outputDir: { type: 'string', description: 'Where the shots are.' },
      files: { type: 'array', items: { type: 'string' }, description: 'The shots written.' },
      manifest: { type: 'string', description: 'The JSON with every shot\'s pose.' },
      audit: AUDIT_OUTPUT,
    },
    outputRequired: ['name', 'shots', 'solver'],
  }),
  buildCoreRecord({
    parentTool: 'inspect', action: 'audit_store_shots', domain: D, family: F,
    editorStates: ['edit', 'simulate', 'pie'],
    summary: 'Hold a set of storefront images to a store\'s spec: each file\'s format and size on disk, its resolution and aspect ratio, and its exposure (mean display luma within range, enough spread, little crushed or blown), and the set\'s count and near duplicates (every pair of the images read compared with LDR-FLIP at 480x270, or at the size the two share when one is smaller; at or below duplicateFlip they are the same shot). The defaults are a common storefront floor (1920x1080 or more, 16:9, five to twenty PNG or JPEG files of at most 10 MB); set the fields for a store\'s own rules. The images are a folder\'s (PNG, JPEG, BMP and EXR, by name) or the files listed. verdict pass when nothing is found. Refused: INVALID_ARGUMENT, SECURITY_VIOLATION (outside the project), FILES_NOT_FOUND.',
    topics: ['store screenshot requirements', 'screenshot spec check', 'duplicate screenshots', 'store page images', 'press kit check'],
    whenToUse: ['Before uploading screenshots to a store page, or after compile_store_shots against another store\'s rules.'],
    whenNotToUse: ['Comparing two images for change (use compare_images).'],
    inputProps: {
      folder: { type: 'string', description: 'Project folder holding the images. Not with files.' },
      files: { type: 'array', items: { type: 'string' }, maxItems: 100, description: 'The images, project-relative or absolute inside the project. Not with folder.' },
      ...SPEC,
    },
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_store_shots', folder: 'Saved/EngineWire/StoreShots/Arena_Store' },
    exampleOutput: { success: true, message: '5 images meet the store spec.', verdict: 'pass', count: 5, findings: [], duplicates: [], closestPairFlip: 0.31 },
    outputProps: {
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass when no finding.' },
      count: { type: 'number', description: 'Images audited.' },
      images: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Each image: file, format, bytes, width, height, meanLuma, contrast, clipped, grade.' },
      findings: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'What breaks the spec: file, kind (format, file_size, unreadable, resolution, aspect, too_dark, too_bright, clipped, flat, count, duplicate, not_compared), detail.' },
      duplicates: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Pairs that are the same shot: a, b, flip.' },
      closestPairFlip: { type: 'number', description: 'The smallest mean LDR-FLIP between two images of the set.' },
      spec: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'The spec held to.' },
    },
    outputRequired: ['verdict', 'count', 'findings'],
  }),
];
