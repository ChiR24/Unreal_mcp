/**
 * Ragdoll records: compile_ragdoll (a physics asset compiled from a skeletal mesh's own skin and skeleton) and
 * prove_ragdoll (a physics asset run through five headless Chaos scenarios), answered by the EngineWireCharacter domain
 * pack (plugins/EngineWire/Source/EngineWireCharacter/Private/Ragdoll/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'ragdoll';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const PROOF_INPUT: Record<string, JsonObject> = {
  hitSpeed: { type: 'number', minimum: 0, maximum: 5000, description: 'The speed a hit gives the body it lands on, cm/s (default 300).' },
  seconds: { type: 'number', minimum: 0.1, maximum: 30, description: 'Seconds each scenario runs at 60 Hz (default 3).' },
  maxPenetration: { type: 'number', minimum: 0, description: 'Deepest overlap at rest allowed between bodies that collide, cm (default 0.25).' },
  maxEnergyRatio: { type: 'number', minimum: 1, description: 'Most kinetic energy allowed, over the energy put in (default 3.5).' },
  maxDetachment: { type: 'number', minimum: 0, description: 'Farthest a joint\'s two frames may come apart, cm (default 2.5).' },
  hingeTolerance: { type: 'number', minimum: 0, maximum: 90, description: 'Degrees a hinge may bend past its anatomical extension (default 5).' },
  positionIterations: { type: 'integer', minimum: 0, maximum: 255, description: 'Position solver iterations of the preview component (default 0: what takes the slowest joint error along the body tree\'s longest chain of D joints to a quarter, ln(1/4) / ln(cos^2(pi/(D+1))), at least 8; pass the project\'s own, 8 by default, to prove it there).' },
};

const PROOF_TEXT = 'The proof puts the mesh with the physics asset in a headless preview world with its own Chaos scene, on a floor, stepped at a fixed 60 Hz for seconds (default 3), with positionIterations solver passes (default what takes the slowest joint error along the body tree\'s longest chain of D joints to a quarter, ln(1/4) / ln(cos^2(pi/(D+1))) Gauss-Seidel passes, at least 8), through five scenarios: collapse (standing at rest, it falls), hit_front (an impulse on the front of the upper body), hit_side (on the left of the middle), high_fall (from three metres) and on_front (dropped onto its belly from 20 cm). Rules: interpenetration (bodies that collide overlapping at rest deeper than maxPenetration, default 0.25 cm, measured on their sphyls, spheres and tapered capsules), rest_limits (a joint more than a degree outside its own limits in the reference pose), explosion (a NaN, or kinetic energy above maxEnergyRatio, default 3.5, times the energy put in: the potential energy above the floor plus the hit\'s), detachment (a joint whose two frames come apart more than maxDetachment, default 2.5 cm), inverted_hinges (a knee, elbow or finger bent past its anatomical extension, about the anatomical flexion axis, by more than hingeTolerance, default 5 degrees), accordion (at the end, two joints in a row of one limb or spine folded more than 10 degrees past their limits) and getup (at the end a hand, forearm, upper arm, foot or shank pinned under the trunk, or a lie the get-up table meets with a roll first, a biped on its side or a four-legged body on its back, that the roll cannot leave: the whole body is set rolling toward the lie the table wants over its leading edge on the floor, the furthest shape touching it the way the centre of mass tips, with twice the energy tipping it over that edge takes as one rigid body, 1/2 I w^2 = M g (|c - P| - c_z), and simulated up to 2 s more; it escapes at the first frame it lies the way the table gets up from). One row per scenario gives the energy ratio, the worst detachment and hinge with their joints, the joint and axis furthest past its limits, the hit body and impulse, the folded chains, the pinned limbs, how it lies and, after a roll, the lie it reached (or ended in), its speed and how far the pelvis turned.';

const PROOF_OUTPUT = BOUNDARY('verdict, failedRules, rules {interpenetration, rest_limits, explosion, detachment, inverted_hinges, accordion, getup} each {checked, failed, text}; scenarios [{scenario, what, steps, mass, nan, energyIn, maxKineticEnergy, energyRatio, maxDetachment, detachmentJoint, worstHingeExtension, hingeJoint, worstPastLimits, pastLimitsJoint, hitBody, impulse, accordion, pinned, lies, rolledTo, rollSpeed, rollTurned, pelvisAt}]; overlaps [{a, b, depth}]; notes; stepHz; positionIterations; treeDiameter.');

export const RAGDOLL_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_ragdoll`, action: 'compile_ragdoll', family: F,
    topics: ['make a ragdoll', 'ragdoll from skeletal mesh', 'physics asset from skin', 'ragdoll masses and joint limits', 'physical animation profiles', 'hit reaction table', 'character falls apart in physics'],
    summary: 'Compile a ragdoll physics asset from a skeletal mesh\'s own skin and skeleton, then prove it. Stage 1: the bone tree is read as a body by shape (spine, neck, shoulders, arms, legs, fingers, tails) into classes (pelvis, abdomen, thorax, neck, head, clavicle, upper arm, forearm, hand, finger, thigh, shank, foot, toe, tail); twist and helper bones ride their nearest classed ancestor, fingers their hand unless fingers is true, a biped\'s toes their foot (a toe body between the floor and a leg\'s weight gives way at its joint) while a four-legged body, standing on its toes, keeps them, unless toes says otherwise. Stage 2: one capsule per body from the vertices its bone moves at least minWeight: the principal axis of their weight-weighted covariance (Jacobi eigen-decomposition), the extent from weighted 2% and 98% quantiles along it, the radius the weighted 60% quantile around it, the taper a weighted least-squares line of radius along it; siblings shrink to clearance (default 0.25 cm) but never below 40% of their fit; other bodies that touch at rest are kept from colliding. Written as sphyls: Chaos simulates a tapered capsule as a straight one of mean radius, so the taper is reported (radius0, radius1), not written. Stage 3: masses by Dempster\'s segment fractions (Winter\'s table) of totalMass (default the bodies\' volume at water\'s density), each side\'s limb its segment\'s whole fraction (a left and a right thigh 0.1 each), shared within a segment by volume, tails and other chains by volume, then parent/child ratios clamped to maxMassRatio (default 5:1); motion-aware collision detection and inertia conditioning on,. Stage 4: a joint per body to its parent with the anatomical range of its class (AAOS human values, or canine goniometry for a four-legged body): the frame turned so each range is centred (swing 1 flexion about Z, swing 2 abduction about Y, twist about the bone), hinges bending the way the body bends, an axis with no range locked only when all three are (else a 1 degree hard limit: Chaos locks through a quaternion component that couples with a hinge\'s offset frame), hard limits with projection, mass conditioning on, linear motion locked. Stage 4b (animationPaths): the reference pose is rarely the anatomical position (a T or A pose holds the arms out, and a skeleton with no radius carries the forearm\'s pronation as the wrist\'s twist), so a clip\'s ordinary pose can sit past those ranges and a hard limit holds a driven body off its animation; each joint is read at every key of the clips (30 Hz) as twist and swing angles, and one a key lies past is refitted: past is judged on the limits as written (the 1 degree floor counted), twist beyond its half range or swing radially beyond Chaos\'s swing ellipse of the written halves, in degrees, so a hinge bent off its flexion axis counts; per axis its range becomes the hull of the anatomical one and the keys\' angles widened by clipMargin (default 5 degrees) with its frame turned to the middle, the two swing halves scaled together until every key is inside the swing ellipse, repeated on the turned frame until every key is in (data-driven limits: the anatomy is the floor, the clips widen it). The capsules are posed at every key too, and a pair that comes within the clearance in a clip is kept from colliding, as a pair touching at rest is. Stage 5: physical animation profiles CombatStiff (6 Hz), HitReactMedium (2.5 Hz) and LimpRagdoll (0.6 Hz) on every body as critically damped acceleration drives on orientation only (local drives: the physical animation component zeroes a local drive\'s linear part) (strength w^2, damping 2 zeta w, each multiplied by the body\'s driveLoad: Chaos scales an acceleration drive by the body\'s own inertia, but the body swings its whole subtree, so the load is that subtree\'s composite rigid-body inertia about the joint over the body\'s own, means over axes, and every subtree swings at the profile\'s frequency; each divided by the engine\'s drive scale: the physical animation component multiplies a profile\'s strengths by Chaos\'s constraint drive scales, reported as driveScale, so the spring that reaches the solver is the designed one), each subtree\'s frequency held inside the discrete stability bound of a 60 Hz step, w dt <= 2(sqrt(zeta^2+1) - zeta), with a tenth to spare. Stage 6: a hit-reaction table (from front, back, left, right, above, below onto the upper, middle and lower body: the body facing the hit and the impulse giving it hitSpeed) and a get-up table (how the body lies, read from the belly axis in the pelvis\'s frame, and the get-up for each). ' + PROOF_TEXT,
    whenToUse: ['A character or creature needs a ragdoll that falls, takes hits and gets up without stretching, exploding or folding.', 'A physics asset generated by the editor gives wrong masses, overlapping bodies or limits that bend knees backwards.'],
    whenNotToUse: ['Proving a physics asset that already exists (prove_ragdoll).', 'Editing one body or constraint by hand (the physics asset actions).'],
    inputProps: {
      skeletalMeshPath: STR('The skeletal mesh (LOD 0 source data and skin weights).'),
      outputPath: STR('Where the physics asset is written (default beside the mesh as <mesh>_Ragdoll, or /Game/Ragdolls for engine content); must not exist yet.'),
      totalMass: { type: 'number', minimum: 0.1, description: 'Total mass in kg (default the bodies\' volume at water\'s density).' },
      maxMassRatio: { type: 'number', minimum: 1, maximum: 100, description: 'Largest parent/child mass ratio (default 5).' },
      fingers: { type: 'boolean', description: 'Give fingers bodies of their own (default false: they ride the hand).' },
      toes: { type: 'boolean', description: 'Give toes bodies of their own (default: a four-legged body\'s do, a biped\'s ride the foot).' },
      clearance: { type: 'number', minimum: 0, maximum: 10, description: 'Gap kept between sibling capsules, cm (default 0.25).' },
      minWeight: { type: 'number', minimum: 0, maximum: 1, description: 'Vertices a bone moves at least this much fit its capsule (default 0.3).' },
      animationPaths: { type: 'array', items: { type: 'string' }, description: 'Clips the ragdoll must admit: every key of each inside the joint limits (stage 4b).' },
      clipMargin: { type: 'number', minimum: 0, maximum: 45, description: 'Degrees kept between a clip\'s keys and the limits it widens (default 5).' },
      prove: { type: 'boolean', description: 'Run the five-scenario proof after writing (default true).' },
      assignToMesh: { type: 'boolean', description: 'Make it the mesh\'s physics asset (default false; project meshes only).' },
      save: { type: 'boolean', description: 'Save (default true).' },
      ...PROOF_INPUT,
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      physicsAssetPath: STR('The physics asset.'),
      skeletalMeshPath: STR('The mesh.'),
      quadruped: { type: 'boolean', description: 'Read as a four-legged body.' },
      totalMass: NUM('kg.'),
      bodies: ROWS('One per body: bone, class, parent, mass (kg), radius, fittedRadius (before the clearance pass), length (cm, between the caps), radius0, radius1 (the fitted taper), samples (vertices fitted).'),
      joints: ROWS('One per joint: child, parent, swing1, swing2, twist (half ranges, degrees), hinge, flexMin, flexMax.'),
      noCollidePairs: NUM('Body pairs kept from colliding.'),
      profiles: ROWS('name, askedHz, usedHz, damping, orientationStrength, angularVelocityStrength, positionStrength, velocityStrength (0: the drives are local).'),
      clips: NUM('Clips the limits were widened to admit.'),
      clipContactPairs: NUM('Body pairs kept from colliding because a clip brings them within the clearance.'),
      clipLimits: ROWS('One per joint the clips widened: bone, pastBefore, pastAfter (degrees past the written limits at the worst key: twist, or swing radially past the ellipse), turnedDeg, twist, swing1, swing2, widenedDeg.'),
      driveScale: BOUNDARY('angularStiffness, angularDamping, linearStiffness, linearDamping: what the physical animation component multiplies the written strengths by.'),
      stableBoundHz: NUM('The largest stable natural frequency for a critically damped drive at 60 Hz.'),
      positionIterations: NUM('Position solver iterations to set on the skeletal mesh component that simulates it: what takes the slowest joint error along the body tree\'s longest chain to a quarter under Gauss-Seidel, ln(1/4) / ln(cos^2(pi/(D+1))) for a chain of D joints, at least 8. A component hands every body its own counts, so the asset cannot carry them; its bodies are set to take them.'),
      hitTable: ROWS('from, zone, bodyIndex, bone, impulse {x, y, z} (kg cm/s).'),
      getUp: BOUNDARY('bone (the pelvis), bellyAxis (in its frame), rows [{test, lies, getUp}].'),
      notes: { type: 'array', items: { type: 'string' }, description: 'Bodies fitted from too few vertices, and the like.' },
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule of the proof held.' },
      proof: PROOF_OUTPUT,
      saved: { type: 'boolean', description: 'The asset was saved.' },
      assigned: { type: 'boolean', description: 'It became the mesh\'s physics asset.' },
    },
    outputRequired: ['physicsAssetPath', 'bodies'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_ragdoll', skeletalMeshPath: '/Game/Characters/SKM_Hero', totalMass: 80 },
    exampleOutput: { success: true, message: 'Ragdoll SKM_Hero_Ragdoll: 15 bodies, 14 joints, 80.0 kg; pass', physicsAssetPath: '/Game/Characters/SKM_Hero_Ragdoll.SKM_Hero_Ragdoll', bodies: [{ bone: 'pelvis', class: 'pelvis', mass: 11.2, radius: 14.1, length: 9.8 }], totalMass: 80, verdict: 'pass' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.prove_ragdoll`, action: 'prove_ragdoll', family: F,
    topics: ['test a ragdoll', 'ragdoll explodes', 'ragdoll stretches', 'knees bend backwards in ragdoll', 'physics asset stability check', 'ragdoll gets stuck'],
    summary: 'Prove a physics asset on its skeletal mesh (the mesh\'s own, or physicsAssetPath). It writes nothing. The mesh\'s skeleton is read as a body (classes, chains, belly and lateral axes) for the hinge, accordion and get-up rules. ' + PROOF_TEXT,
    whenToUse: ['A ragdoll must be checked before it ships: overlaps at rest, explosions, stretching joints, knees or elbows bending backwards, bodies folding or getting stuck.'],
    whenNotToUse: ['Making a ragdoll (compile_ragdoll proves what it writes).'],
    inputProps: {
      skeletalMeshPath: STR('The skeletal mesh.'),
      physicsAssetPath: STR('The physics asset (default the mesh\'s own).'),
      ...PROOF_INPUT,
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      physicsAssetPath: STR('The physics asset proved.'),
      skeletalMeshPath: STR('The mesh.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
      failedRules: NUM('Rules that failed.'),
      rules: BOUNDARY('interpenetration, rest_limits, explosion, detachment, inverted_hinges, accordion, getup: each {checked, failed, text}.'),
      scenarios: ROWS('One per scenario: scenario, what, steps, mass, nan, energyIn, maxKineticEnergy, energyRatio, maxDetachment, detachmentJoint, worstHingeExtension, hingeJoint, worstPastLimits, pastLimitsJoint (joint and axis), hitBody, impulse, accordion, pinned, lies, rolledTo, rollSpeed, rollTurned, pelvisAt.'),
      overlaps: ROWS('Pairs overlapping at rest: a, b, depth (cm).'),
      outsideAtRest: ROWS('Joints more than a degree outside their limits in the reference pose.'),
      notes: { type: 'array', items: { type: 'string' }, description: 'Shapes not measured, and the like.' },
      stepHz: NUM('The fixed step rate.'),
      positionIterations: NUM('Position solver iterations the preview component ran.'),
      treeDiameter: NUM('The body tree\'s longest path, in joints.'),
    },
    outputRequired: ['verdict', 'rules'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'prove_ragdoll', skeletalMeshPath: '/Game/Characters/SKM_Hero' },
    exampleOutput: { success: true, message: 'Ragdoll proof of SKM_Hero_PhysicsAsset on SKM_Hero: fail', verdict: 'fail', failedRules: 1, rules: { interpenetration: { checked: 91, failed: 0 }, accordion: { checked: 5, failed: 1 } } },
  }),
];
