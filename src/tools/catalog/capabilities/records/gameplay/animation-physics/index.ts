/**
 * animation_physics capability record catalog: the authoring shards
 * (authoring-1/2/3) plus the skeleton shards, folded by
 * ANIMATION_PHYSICS_FOLDS into ANIMATION_PHYSICS_SOURCES.
 */
import type { CapabilityRecordSource } from '../../../model.js';

import { ANIM_AUTHORED_1 } from './authoring-1.data.js';
import { ANIM_AUTHORED_2 } from './authoring-2.data.js';
import { ANIM_AUTHORED_3 } from './authoring-3.data.js';
import { SKELETON_RECORDS } from './skeleton.data.js';
import { DESTRUCTION_RECORDS } from './destruction.data.js';
import { SIM_CACHE_RECORDS } from './sim-cache.data.js';
import { DEFORMABLE_RECORDS } from './deformable.data.js';
import { GROOM_RECORDS } from './groom.data.js';
import { CLOTH_DATAFLOW_RECORDS } from './cloth-dataflow.data.js';
import { MUTABLE_RECORDS } from './mutable.data.js';
import { FACIAL_RECORDS } from './facial.data.js';
import { AUTO_RIG_RECORDS } from './auto-rig.data.js';
import { RAGDOLL_RECORDS } from './ragdoll.data.js';
import { LOCOMOTION_RECORDS } from './locomotion.data.js';
import { PHYSICS_ANIMATION_RECORDS } from './physics-animation.data.js';
import { STYLIZED_RIG_RECORDS } from './stylized-rig.data.js';
import { METAHUMAN_RIG_RECORDS } from './metahuman-rig.data.js';
import { FLIGHT_RECORDS } from './simulation/flight.data.js';
import { ORBIT_RECORDS } from './simulation/orbits.data.js';
import { VEHICLE_RECORDS } from './simulation/vehicle.data.js';
import { WEATHER_SURFACE_RECORDS } from './simulation/weather-surfaces.data.js';
import { FIRE_SPREAD_RECORDS } from './simulation/fire-spread.data.js';
import { PHYSICS_PUZZLE_RECORDS } from './simulation/physics-puzzle.data.js';
import { SOIL_SINKAGE_RECORDS } from './simulation/soil-sinkage.data.js';
import { applyFolds } from '../../shared/fold.js';
import { ANIMATION_PHYSICS_FOLDS } from '../../folds/animation-physics.folds.js';

/** The authored records before folding; per-action contract tests pin these. */
export const ANIMATION_PHYSICS_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...ANIM_AUTHORED_1,
  ...ANIM_AUTHORED_2,
  ...ANIM_AUTHORED_3,
  ...SKELETON_RECORDS,
  ...DESTRUCTION_RECORDS,
  ...SIM_CACHE_RECORDS,
  ...DEFORMABLE_RECORDS,
  ...GROOM_RECORDS,
  ...CLOTH_DATAFLOW_RECORDS,
  ...MUTABLE_RECORDS,
  ...FACIAL_RECORDS,
  ...AUTO_RIG_RECORDS,
  ...RAGDOLL_RECORDS,
  ...LOCOMOTION_RECORDS,
  ...PHYSICS_ANIMATION_RECORDS,
  ...STYLIZED_RIG_RECORDS,
  ...METAHUMAN_RIG_RECORDS,
  ...ORBIT_RECORDS,
  ...FLIGHT_RECORDS,
  ...VEHICLE_RECORDS,
  ...WEATHER_SURFACE_RECORDS,
  ...FIRE_SPREAD_RECORDS,
  ...PHYSICS_PUZZLE_RECORDS,
  ...SOIL_SINKAGE_RECORDS,
];

export const ANIMATION_PHYSICS_SOURCES: readonly CapabilityRecordSource[] = applyFolds(ANIMATION_PHYSICS_UNFOLDED_SOURCES, ANIMATION_PHYSICS_FOLDS, 'animation_physics');
