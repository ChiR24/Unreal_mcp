/**
 * Measured material records (2 actions, lighting family): compile_measured_material fits a Substrate slab to a measured
 * BRDF from the MERL database; audit_measured_material holds the engine's drawn material to the measurement under lights
 * the fit never saw.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { int, num, str } from '../../shared/schema-props.js';

const F = 'lighting';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const ANGLES = { type: 'array', items: { type: 'number', minimum: 1, maximum: 160 }, minItems: 1, maxItems: 16 } as const;
const MEASUREMENT = {
  measurement: str('The MERL BRDF to match: the path of its .binary file (90 x 90 x 180 samples of three channels, as the MERL database ships them) on the editor\'s machine (a caller held to some paths reads only a file inside the project folder: PATH_NOT_PERMITTED).'),
};
const JUDGE_IN = {
  heldOutLightAngles: { ...ANGLES, description: 'The lights the proof draws under, degrees between the light and the view, each once (default [15, 35, 55, 75]); none may read a theta_d bin of the measurement a training angle reads: a training frame reads the theta_d = angle / 2 slice and a proof frame, its sphere seen in perspective, every slice within 7.07 degrees of its angle, over 2, in 1-degree bins. An angle whose frame holds no measured sample is refused.' },
  exposureTolerance: { type: 'number', minimum: 0.001, maximum: 4, description: 'Each held-out frame\'s threshold is the measurement\'s own frame against itself this much brighter (HDR-FLIP; default 0.1, 10%).' },
  flipThreshold: { type: 'number', minimum: 0, maximum: 1, description: 'A fixed mean HDR-FLIP threshold instead of the exposure tolerance\'s.' },
  frameSize: { type: 'integer', minimum: 64, maximum: 1024, description: 'The proof frames\' side, pixels (default 256).' },
  framesDir: str('A folder inside the project (project-relative, or absolute inside the project folder; SECURITY_VIOLATION otherwise), made when missing, to write each proof frame to, linear PFM: <measurement>_<frame index>_<light angle>_engine (the whole frame as drawn), _measured and _model (the judged pixels); each frame\'s files are listed in its files.'),
  tau: { type: 'number', minimum: 0.00001, description: 'The compression knee of the fit\'s residual log(1 + f cos(theta_i) / tau), 1/sr (default 0.001).' },
};
const SLAB = { ...BOUNDARY, description: '{diffuseAlbedo, f0, f90 ([r, g, b]), roughness, hazeWeight, hazeRoughness}: the slab\'s parameters.' };
const AUDIT_OUT = {
  verdict: str('pass or fail.'), why: str('Why it failed.'),
  material: str('The instance judged.'), measurement: str('The measurement\'s name.'), slab: SLAB,
  gbuffer: str('adaptive (the slab itself reaches the lights: shader model 6 desktop) or blendable (the legacy GBuffer: shader model 5 and mobile): the path the model follows.'),
  shadingQuality: str('full or approximate (r.Substrate.ShadingQuality 0): the visibility and energy terms the model follows.'),
  energyConservation: { type: 'boolean', description: 'Whether the renderer applies multiple scattering and energy preservation (and so the model).' },
  roughDiffuse: { type: 'boolean', description: 'Whether the renderer\'s diffuse is EON rather than Lambert (r.Substrate.RoughDiffuse).' },
  heldOutError: num('The compressed residual of the slab against the measurement, RMS over the pixels of frames at the held-out light angles.'),
  heldOutSamples: int('Light and view pairs it is over.'),
  frames: { type: 'array', items: BOUNDARY, description: 'Per held-out light: {lightAngle, flipMeasured (engine against measurement), flipTolerance (the measurement against itself exposureTolerance brighter), limit, passed, flipModel (engine against the fitted model drawn per pixel: the engine shading what the fit says), flipFit (model against measurement: the fit\'s own error, drawn), radianceRatio (engine over model, summed over the sphere), pixels, files (with framesDir: the engine, measured and model frames written)}.' },
  failed: int('Held-out frames over their limit.'), exposureTolerance: num('The tolerance used.'), flipThreshold: num('The fixed threshold, when given.'),
  worstFlipMeasured: num('The largest flipMeasured.'), worstFlipModel: num('The largest flipModel.'),
};

export const MEASURED_MATERIAL_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'build_environment.audit_measured_material', action: 'audit_measured_material', family: F,
    topics: ['check a measured material', 'does the material match the measurement', 'audit brdf fit', 'merl material check'],
    summary: 'Hold a measured material\'s Substrate slab instance to its MERL measurement, writing nothing but the proof frames to framesDir when it is given. A preview world with nothing in it but a finely tessellated sphere (256 x 128, its vertex normals the sphere\'s own) wearing the instance and one directional light (no sky, atmosphere or shadow, a point source, pi lux so a white Lambertian surface reads 1), at each held-out angle between the light and the view (each such frame is the theta_d = angle / 2 slice of the measurement, one the fit never saw). The engine draws the sphere in linear scene colour; for every pixel whose ray meets the sphere within 98.5% of its radius, the measurement (read trilinearly between its bins) and the fitted model are drawn from the same ray as f(L, V) E cos(theta_i) in the sphere\'s tangent frame there; pixels the measurement has no sample for are left out of all three. Mean HDR-FLIP over those pixels: engine against measurement (the rule: under every held-out light at most the measurement\'s own frame against itself exposureTolerance brighter, or flipThreshold when given), engine against model, model against measurement. The model follows the path this editor renders with (gbuffer, shadingQuality, energyConservation, roughDiffuse). Needs an editor that renders, Substrate on, and an engine whose Substrate slab has a haze lobe. Refused: SUBSTRATE_UNAVAILABLE, MISSING_REQUIRED_PARAMETER, MEASUREMENT_NOT_FOUND, INVALID_MEASUREMENT, MATERIAL_NOT_FOUND, RENDER_FAILED, PIE_ACTIVE, INVALID_ARGUMENT, PATH_NOT_PERMITTED, SECURITY_VIOLATION.',
    whenToUse: ['A measured material should be checked against its measurement under new light.'],
    whenNotToUse: ['Making it: compile_measured_material.'],
    inputProps: {
      ...MEASUREMENT,
      material: str('The instance to judge (default /Game/EngineWire/LookDev/MI_Measured_<measurement\'s file name, - as _>, as compile names it).'),
      ...JUDGE_IN,
    },
    outputProps: AUDIT_OUT,
    required: ['measurement'], effect: 'read', behavior: { longRunning: true },
    // Proof frames written to a folder of the caller's choosing replace any file of the same name there.
    policyOverride: { raisedBy: { framesDir: 'write' } }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'audit_measured_material', measurement: '/data/merl/gold-metallic-paint.binary' },
  }),
  buildRecord({
    id: 'build_environment.compile_measured_material', action: 'compile_measured_material', family: F,
    topics: ['measured material', 'merl brdf', 'fit a brdf', 'substrate material from measurement', 'real-world material', 'physically measured paint metal plastic fabric'],
    summary: 'Make a Substrate material from a measured BRDF (the MERL database, Matusik et al. 2003): the slab\'s diffuse albedo, F0, F90, roughness and haze (second roughness and its weight) fitted to the measurement, kept as /Game/EngineWire/LookDev/MI_Measured_<name> of the shared parent M_LookDevSlab. The model is the slab as this editor\'s renderer shades it under a directional light, on its own path (shading): Lambert diffuse, or the engine\'s EON rough diffuse (Portsmouth et al. 2025) where r.Substrate.RoughDiffuse is on; GGX with the exact height-correlated Smith visibility (its linear approximation at r.Substrate.ShadingQuality 0), Schlick between F0 and F90 with F90 scaled by the specular micro-occlusion saturate(50 max(F0)); with energy conservation (always on the adaptive GBuffer, on the blendable one only with r.Material.EnergyConservation), Kulla-Conty multiple scattering and energy preservation from the GGX directional albedo (tabulated 32 x 32 as the engine does, by quadrature over the visible normals; achromatic at shading quality 0); the haze lobe lerped in by its weight; the diffuse scaled by the specular\'s energy preservation. Where the renderer uses the blendable GBuffer (shader model 5, mobile), the model follows it: the slab exported as base colour, metallic, specular and one roughness and read back with F90 1, so there F90 and haze are held (1 and off) and not fitted. The fit is Levenberg-Marquardt with Marquardt\'s diagonal scaling over the twelve parameters, each mapped to its range by a logistic, from eight starts (dielectric and metallic, sharp and broad, with and without haze; four on the blendable GBuffer), the best kept, minimising per channel the difference of log(1 + f cos(theta_i) / tau) between model and measurement over the pixels of sphere frames lit at the training light angles only: each frame is one theta_d slice of the measurement, sampled over theta_h (square-root scale) and phi_d, each sample weighted by the pixels it stands for. audit_measured_material then proves it under the held-out lights (proof, verdict). The engine\'s slab is not reciprocal (its energy terms follow the view) while a measurement is, which sets a floor on the fit. A failed save leaves the instance as it was (a new one is not kept). Refused: SUBSTRATE_UNAVAILABLE, MISSING_REQUIRED_PARAMETER, MEASUREMENT_NOT_FOUND, INVALID_MEASUREMENT, FIT_FAILED, MATERIAL_FAILED, SAVE_FAILED, PIE_ACTIVE, INVALID_ARGUMENT, PATH_NOT_PERMITTED (the shared parent or the instance is outside the caller\'s paths; nothing is changed), ASSET_EXISTS (an asset other than an earlier measured material holds the instance\'s name; nothing is changed), SECURITY_VIOLATION.',
    whenToUse: ['A material should look like a real measured one (paint, metal, plastic, fabric) from the MERL database.'],
    whenNotToUse: ['A stylized look: compile_toon_look.', 'Glass: compile_glass.'],
    inputProps: {
      ...MEASUREMENT,
      name: str('The material\'s name, letters, digits, _ and - (default the measurement\'s file name, - as _).'),
      trainLightAngles: { ...ANGLES, description: 'The lights the fit sees, degrees between the light and the view, each once (default [5, 25, 45, 65, 85]); an angle whose frame holds no measured sample is refused.' },
      maxIterations: { type: 'integer', minimum: 1, maximum: 500, description: 'Levenberg-Marquardt iterations per start (default 60).' },
      ...JUDGE_IN,
    },
    outputProps: {
      verdict: str('The proof\'s verdict.'), proof: { ...BOUNDARY, description: 'audit_measured_material on the compiled instance.' },
      proofError: str('Why the proof could not run (CODE: reason).'),
      instance: str('The kept instance.'), slab: SLAB,
      fit: { ...BOUNDARY, description: '{trainError, heldOutError (compressed residual, RMS over the training and held-out frames\' pixels), samples, heldOutSamples, iterations, starts, seconds, tau, gbuffer, shadingQuality, energyConservation, roughDiffuse}.' },
      undo: { ...BOUNDARY, description: 'Editor undo: {undoable false, reasonCode, reason}, as the instance is saved to disk.' },
    },
    required: ['measurement'], effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    exampleInput: { action: 'compile_measured_material', measurement: '/data/merl/gold-metallic-paint.binary' },
  }),
];
