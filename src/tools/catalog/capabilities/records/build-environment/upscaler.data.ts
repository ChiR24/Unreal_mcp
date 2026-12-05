/**
 * Upscaler records (2 actions), answered by the EngineWireRendering domain pack
 * (plugins/EngineWire/Source/EngineWireRendering/Private/Upscale/): verify_upscaler, configure_upscaler.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildRecord } from './helpers.js';
import { bool, num, str } from '../shared/schema-props.js';

const F = 'render';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const RESOLUTION = (description: string): JsonObject => ({ type: 'array', items: { type: 'integer', minimum: 1 }, minItems: 2, maxItems: 2, description });
const UPSCALERS = ['tsr', 'taa', 'fxaa', 'msaa', 'none', 'dlss', 'fsr', 'xess'];
const MODES = ['native', 'ultra_quality', 'quality', 'balanced', 'performance', 'ultra_performance'];

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (multiple_upscalers, vendor_without_temporal, spatial_upscale, msaa_deferred, wpo_without_velocity, dynamic_resolution_range, screen_percentage_too_low), count, text, at.'),
  notes: ROWS('Worth knowing: below_tsr_range, vendor_installed_unused, vendor_not_running, project_default_differs, automatic_screen_percentage, fxaa_only; check, count, text, at.'),
  method: str('What upscales: a vendor upscaler running on the temporal pass (dlss, fsr, xess), else the anti-aliasing method.'),
  antiAliasingMethod: { type: 'string', enum: ['none', 'fxaa', 'taa', 'msaa', 'tsr'], description: 'r.AntiAliasingMethod.' },
  screenPercentage: num('The screen percentage rendered at (r.ScreenPercentage, else the manual default).'),
  outputResolution: RESOLUTION('The display resolution judged, [width, height].'),
  inputResolution: RESOLUTION('The resolution rendered before upscaling, [width, height].'),
  vertexVelocity: bool('World Position Offset writes velocity (r.Velocity.EnableVertexDeformation, with r.VelocityOutputPass).'),
  wpoPrimitives: num('Visible primitives in the level whose materials use World Position Offset.'),
  vendors: ROWS('DLSS, FSR, XeSS: name, present (its plugin running), enabled.'),
};

export const UPSCALER_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.verify_upscaler', action: 'verify_upscaler', family: F,
    topics: ['check upscaler', 'tsr ghosting', 'dlss not working', 'fsr not working', 'xess setup', 'blurry upscaling', 'foliage smearing tsr', 'screen percentage check', 'anti aliasing check'],
    summary: 'Check how the frame is upscaled and anti-aliased, changing nothing: the engine\'s method (r.AntiAliasingMethod: TSR, TAA, FXAA, MSAA, none), the screen percentage and the input resolution it gives at outputResolution (default the active viewport, else 1920x1080), and the vendor upscalers (DLSS, FSR 4/3/2, XeSS) found by the console variables their plugins register. Problems: two upscalers on at once, a vendor upscaler with no temporal pass to replace, a screen percentage under 100 with no temporal upscaler (spatial_upscale), MSAA on the deferred renderer, World Position Offset materials in the level writing no velocity under a temporal upscaler (wpo_without_velocity: they smear), a dynamic resolution range upside down, under 25%. Notes: TSR under its 50% design range, vendor plugins present but off or enabled but not running, the editor\'s method differing from the project default.',
    whenToUse: ['Moving foliage or animated materials smear or ghost, the image is blurry at a lower screen percentage, or a DLSS/FSR/XeSS plugin seems to do nothing.', 'Before shipping, to prove the project upscales as intended.'],
    whenNotToUse: ['The upscaler should be changed (configure_upscaler); only the screen percentage should change (configure_screen_percentage).'],
    inputProps: { outputResolution: RESOLUTION('The display resolution to judge, [width, height] (default the active viewport, else 1920x1080).') },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', behavior: { idempotency: 'idempotent' }, latency: 'instant', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'verify_upscaler', outputResolution: [3840, 2160] },
    exampleOutput: { success: true, message: 'Upscaling checked (tsr at 50%): problems.', verdict: 'problems', problems: [{ check: 'wpo_without_velocity', count: 412, text: '412 primitives move their vertices with World Position Offset and write no velocity for it (r.Velocity.EnableVertexDeformation 0, r.VelocityOutputPass 0): tsr smears them. Set r.Velocity.EnableVertexDeformation 1.', at: ['SM_Tree_01'] }], method: 'tsr', screenPercentage: 50, inputResolution: [1920, 1080] },
  }),
  buildRecord({
    id: 'build_environment.configure_upscaler', action: 'configure_upscaler', family: F,
    topics: ['enable dlss', 'enable fsr', 'enable xess', 'set tsr quality', 'upscaler quality mode', 'switch anti aliasing', 'turn on tsr', 'performance mode upscaling'],
    summary: 'Set the upscaler: upscaler (tsr, taa, fxaa, msaa, none, or a vendor upscaler dlss, fsr, xess, which runs on the temporal pass: TSR, or TAA where TAA already runs; the other vendors are turned off) and the resolution it upscales from, by mode (native 100%, ultra_quality, quality 66.7%, balanced 58%, performance 50%, ultra_performance 33.3%; XeSS by its own ratios: quality 58.8%, balanced 50%, performance 43.5%; FSR and XeSS also get their quality variable) or screenPercentage (10-200, over mode). fixVelocity (default true) turns on velocity for World Position Offset when a temporal upscaler would smear the level\'s WPO materials. Variables are set at no lower rank than they hold; persist also writes the project defaults (Project Settings > Rendering: default anti-aliasing, manual screen percentage, vertex velocity) to DefaultEngine.ini. Answers with verify_upscaler\'s checks and the variables changed. A vendor whose plugin is absent, or enabled but not running on this RHI, is refused with UPSCALER_NOT_INSTALLED; a variable that does not take with CVAR_UNAVAILABLE.',
    whenToUse: ['The project should upscale with TSR or a vendor upscaler at a given quality, or verify_upscaler found a setup to fix.'],
    whenNotToUse: ['The setup should only be checked (verify_upscaler).'],
    inputProps: {
      upscaler: { type: 'string', enum: UPSCALERS, description: 'What upscales or anti-aliases.' },
      mode: { type: 'string', enum: MODES, description: 'Quality mode: the screen percentage it renders at (omitted with no screenPercentage: unchanged).' },
      screenPercentage: { type: 'number', minimum: 10, maximum: 200, description: 'The screen percentage to render at, over mode.' },
      fixVelocity: bool('Turn on velocity for World Position Offset when the level has WPO materials and a temporal upscaler (default true).'),
      persist: bool('Also write the project defaults to DefaultEngine.ini (default false: this editor session only).'),
      outputResolution: RESOLUTION('The display resolution the result is judged at (default the active viewport, else 1920x1080).'),
    },
    required: ['upscaler'],
    outputProps: { ...CHECKS, changed: ROWS('Each console variable set: variable, from, to.'), persisted: { type: 'array', items: { type: 'string' }, description: 'Project settings written.' }, saved: bool('DefaultEngine.ini was written (with persist).') },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', behavior: { idempotency: 'idempotent' }, latency: 'instant', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'configure_upscaler', upscaler: 'tsr', mode: 'quality', persist: true },
    exampleOutput: { success: true, message: 'Upscaling set to tsr at 67%: ok.', verdict: 'ok', method: 'tsr', screenPercentage: 66.7, changed: [{ variable: 'r.ScreenPercentage', from: '100', to: '66.7' }], persisted: ['DefaultFeatureAntiAliasing', 'DefaultManualScreenPercentage', 'DefaultScreenPercentageDesktopMode'], saved: true },
  }),
];
