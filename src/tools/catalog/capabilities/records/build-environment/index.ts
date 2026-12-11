/**
 * build_environment catalog: 171 authored CapabilityRecordSource entries
 * aggregated from family-sharded data files, folded by BUILD_ENVIRONMENT_FOLDS
 * into the 61 shipped records.
 *
 * Each authored entry is a CapabilityRecordSource (hashes are computed at parse
 * time by createCapabilityRecord / parseCapabilityCatalog). The authored set
 * equals the 151-action source set from the normalization inventory plus
 * compile_terrain, audit_terrain, plan_road_network, the 3 building, 2 interior, 2 vegetation, 2 weathering, 2 weather cycle, 2 archviz, 2 lighting mood and 2 volumetric lighting actions; the folded
 * records count toward ALL_CAPABILITY_RECORD_COUNT (records/aggregate.ts), which
 * throws on any drift.
 *
 * Family shards:
 *   landscape      16   foliage       14   procedural      5
 *   lighting       15   render-raytrace 18  render-postprocess 22
 *   render-screen  13   spline        23   atmosphere     12
 *   weather         5   water          8   decal           3
 *   terrain         2   building       3   vegetation      2
 *   interior        2   weather-cycle  2   archviz         2
 *   lighting-mood   2   volumetric     2
 *   Total: 171
 */
import type { CapabilityRecordSource } from '../../model.js';
import { ARCHVIZ_RECORDS } from './archviz.data.js';
import { ATMOSPHERE_RECORDS } from './atmosphere.data.js';
import { BUILDING_RECORDS } from './building.data.js';
import { DECAL_RECORDS } from './decal.data.js';
import { FOLIAGE_RECORDS } from './foliage.data.js';
import { INTERIOR_RECORDS } from './interior.data.js';
import { LANDSCAPE_RECORDS } from './landscape.data.js';
import { LIGHTING_RECORDS } from './lighting/lighting.data.js';
import { LIGHTING_MOOD_RECORDS } from './lighting/lighting-mood.data.js';
import { VOLUMETRIC_LIGHTING_RECORDS } from './lighting/volumetric-lighting.data.js';
import { TOON_LOOK_RECORDS } from './lighting/toon-look.data.js';
import { GLASS_RECORDS } from './lighting/glass.data.js';
import { MEASURED_MATERIAL_RECORDS } from './lighting/measured-material.data.js';
import { PROCEDURAL_RECORDS } from './procedural.data.js';
import { RENDER_POSTPROCESS_RECORDS } from './render/postprocess.data.js';
import { RENDER_RAYTRACE_RECORDS } from './render/raytrace.data.js';
import { RENDER_SCREEN_RECORDS } from './render/screen.data.js';
import { SPLINE_RECORDS } from './spline.data.js';
import { TERRAIN_RECORDS } from './terrain.data.js';
import { VEGETATION_RECORDS } from './vegetation.data.js';
import { WATER_RECORDS } from './water.data.js';
import { WEATHERING_RECORDS } from './weathering.data.js';
import { WATER_PROOF_RECORDS } from './water-proof.data.js';
import { UNDERWATER_RECORDS } from './underwater.data.js';
import { UPSCALER_RECORDS } from './upscaler.data.js';
import { LANE_RECORDS } from './lanes.data.js';
import { WEATHER_RECORDS } from './weather.data.js';
import { WEATHER_CYCLE_RECORDS } from './weather-cycle.data.js';
import { applyFolds } from '../shared/fold.js';
import { BUILD_ENVIRONMENT_FOLDS } from '../folds/build-environment.folds.js';

/** The authored records before folding; per-action contract tests pin these. */
export const BUILD_ENVIRONMENT_UNFOLDED_SOURCES: readonly CapabilityRecordSource[] = [
  ...LANDSCAPE_RECORDS,
  ...TERRAIN_RECORDS,
  ...FOLIAGE_RECORDS,
  ...VEGETATION_RECORDS,
  ...PROCEDURAL_RECORDS,
  ...BUILDING_RECORDS,
  ...INTERIOR_RECORDS,
  ...LIGHTING_RECORDS,
  ...LIGHTING_MOOD_RECORDS,
  ...VOLUMETRIC_LIGHTING_RECORDS,
  ...TOON_LOOK_RECORDS,
  ...GLASS_RECORDS,
  ...MEASURED_MATERIAL_RECORDS,
  ...RENDER_RAYTRACE_RECORDS,
  ...RENDER_POSTPROCESS_RECORDS,
  ...RENDER_SCREEN_RECORDS,
  ...SPLINE_RECORDS,
  ...ATMOSPHERE_RECORDS,
  ...WEATHER_RECORDS,
  ...WEATHER_CYCLE_RECORDS,
  ...ARCHVIZ_RECORDS,
  ...WATER_RECORDS,
  ...WATER_PROOF_RECORDS,
  ...UNDERWATER_RECORDS,
  ...UPSCALER_RECORDS,
  ...LANE_RECORDS,
  ...DECAL_RECORDS,
  ...WEATHERING_RECORDS,
];

export const BUILD_ENVIRONMENT_SOURCES: readonly CapabilityRecordSource[] = applyFolds(BUILD_ENVIRONMENT_UNFOLDED_SOURCES, BUILD_ENVIRONMENT_FOLDS, 'build_environment');

