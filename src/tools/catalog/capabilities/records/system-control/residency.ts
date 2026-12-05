/**
 * system_control texture_residency: the memory the loaded level's textures hold now, as the texture streamer has left
 * them. The plugin's Domains/Performance/Residency reads it.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const ROW = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;

export const RESIDENCY_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: 'system_control',
    action: 'texture_residency',
    domain: 'performance',
    family: 'performance',
    editorStates: ['edit', 'pie', 'simulate'],
    topics: ['texture residency', 'resident mips', 'texture streaming', 'streamed texture memory', 'texture memory now', 'which textures are loaded', 'did the texture memory drop', 'wanted mips', 'streaming pool'],
    summary: 'The memory the loaded level\'s textures hold now, as the texture streamer has left them, beside what they would hold whole. Every texture the level\'s primitives load (what the materials of every slot of every component reference), largest resident first: ' +
      'streamed, mips, residentMips, requestedMips (what the streamer asked for, pending when above residentMips), residentMB, fullMB, heldBy (the components whose materials reference it). ' +
      'settleSeconds first lets the streamer finish: one update over every streamed texture, then every pending mip read completed, at most that long. Read the memory before and after a change to see what it freed, without a trace. ' +
      'The editor keeps a loaded texture\'s mips until the streamer drops them, and drops only over its pool (r.Streaming.PoolSize) unless r.Streaming.DropMips says otherwise; with r.TextureStreaming off every texture stays whole.',
    whenToUse: ['Checking what a budget plan, a texture size change or a material swap freed, as resident memory.', 'Finding the textures holding the most memory in the view now.'],
    whenNotToUse: ['Judging the level against budgets: use audit_budgets (whole sizes at every mip).', 'Memory over time, frame by frame: capture_insights_trace with stats, then analyze_trace counters.'],
    inputProps: {
      textures: { type: 'array', items: { type: 'string' }, description: 'Only these textures (object or package paths). One no component references is listed under notHeld.' },
      settleSeconds: { type: 'number', minimum: 0, maximum: 120, description: 'Let the streamer update every texture and finish its reads first, at most this long (default 0: as it is).' },
      limit: { type: 'integer', minimum: 0, description: 'Textures listed, largest resident first (default 50); the totals count all.' },
    },
    required: [],
    outputProps: {
      textures: { type: 'array', items: ROW, description: '{texture, streamed, mips, residentMips, requestedMips, residentMB, fullMB, heldBy}, largest resident first.' },
      count: { type: 'integer', description: 'Textures the level holds (of those named, when textures is sent).' },
      moreNotShown: { type: 'integer' },
      residentMB: { type: 'number', description: 'Their resident mips\' memory now.' },
      fullMB: { type: 'number', description: 'Their memory at every mip.' },
      streaming: { type: 'boolean', description: 'Whether r.TextureStreaming is on.' },
      requestsPending: { type: 'integer', description: 'With settleSeconds: mip reads still pending when it ran out (0: settled).' },
      notHeld: { type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description: 'Named textures no component of the level references: loaded ones with the same fields as textures (heldBy 0: what the editor still keeps of it), else {texture, loaded: false}.' },
      notHeldResidentMB: { type: 'number', description: 'What the loaded notHeld textures still hold.' },
      world: { type: 'string' },
    },
    outputRequired: ['textures', 'count', 'residentMB', 'fullMB'],
    effect: 'read',
    dispatchAction: 'texture_residency',
    exampleInput: { action: 'texture_residency', settleSeconds: 10, limit: 5 },
    exampleOutput: {
      success: true, message: '12 texture(s) the level holds: 40.25 MB resident of 96.00 MB whole.',
      textures: [{ texture: '/Game/Props/T_Crate_D.T_Crate_D', streamed: true, mips: 12, residentMips: 11, requestedMips: 11, residentMB: 4.0, fullMB: 5.333, heldBy: 6 }],
      count: 12, moreNotShown: 11, residentMB: 40.25, fullMB: 96, streaming: true, requestsPending: 0, world: '/Game/Maps/Yard',
    },
  }),
];
