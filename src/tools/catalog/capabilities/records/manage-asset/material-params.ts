// Material parameter, property, function, and instance records.
// Path param names mirror the field the native handler reads, which is assetPath for some
// actions and materialPath for others; the split is deliberate, not an inconsistency to tidy.
// The material reads and the compile read BOTH (assetPath, then materialPath), so they declare both.

import type { CapabilityRecordSource } from '../../model.js';
import { arr, arrObj, BLEND_MODE, bool, ex, LOW, MATERIAL_DOMAIN, num, READ, READ_POLICY, r, refObj, SHADING_MODEL, str, TRANSLUCENCY_LIGHTING_MODE, WRITE, WRITE_POLICY } from './builder.js';
import { schema } from '../shared/record-presets.js';

const MAT = str('Material /Game asset path.');
// The property setters also take a material instance, whose value becomes an override of its parent.
const MAT_OR_INSTANCE = str('Material or material instance /Game asset path; an instance takes the value as an override of its parent (every property but the domain).');
const MATFN = str('Material function /Game asset path.');
const MINST = str('Material instance /Game asset path.');
// The other spelling of the path a read takes (see the header): declared so the folded info/compile
// variants, which spell it differently, do not each look like the only reader of one of the two.
const MAT_ALIAS = str('Material asset path (accepted in place of assetPath).');
// Every material edit below reads `save` and defaults it to true.
const SAVE = bool('Save the asset afterwards. Defaults to true; pass false to keep the change in memory only.');
// A material info read can narrow its output: which sections, and which nodes' connections.
const INFO_FILTERS = {
  filter: str('Which sections to return: parameters, expressions, connections, or all (default); another word is refused.'),
  nodeId: str('A node, by the id the graph lists: material and function report only the connections touching it; node_properties and node_connections describe it; node_chain and subgraph start from it (node_chain also takes it as startNodeId; subgraph needs it unless orphansOnly is true).'),
  nodeIds: arr('Only report connections touching these nodes.'),
};
const OK = schema({ success: bool('Operation succeeded.'), details: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'Operation details.' } }, ['success']);

// get_material_info shares none of `OK`'s fields: the handler
// (…/MaterialAuthoring/Queries/…GetMaterialInfo.cpp) emits assetType/nodeCount/
// domain/blendMode/twoSided/parameters/inputs and never sets `details`. Under
// the generic OK schema, output projection therefore discarded the entire
// payload and "Material info retrieved." carried nothing — leaving no way to
// verify anything create_material claims to have set.
// A material that fails to translate renders as the default material; compiled
// used to be true regardless, so the caller never learned the graph was broken.
const COMPILE_OK = schema({
  success: bool('Operation succeeded.'),
  assetPath: str('Compiled asset path.'),
  assetType: str('Material or MaterialFunction.'),
  compiled: bool('False when the material does not compile; compileErrors says why. Absent with compileErrors for a material function, which compiles nothing of its own.'),
  compileErrors: arr('Compile errors from the material translator and, once it has finished, the shader compile (where a Custom node\'s HLSL fails); empty when it compiles.'),
  saved: bool('Whether the asset was saved.'),
}, ['success']);

const MATERIAL_INFO_OK = schema({
  success: bool('Operation succeeded.'),
  assetType: str('Asset type: Material, MaterialFunction or MaterialInstance.'),
  parent: str('MaterialInstance: the material or instance it overrides.'),
  baseMaterial: str('MaterialInstance: the material at the root of its parent chain, which owns the node graph.'),
  parameterOverrides: arrObj('MaterialInstance: each overridden parameter (name, type scalar, vector, texture or staticSwitch, value).'),
  nodeCount: num('Number of expression nodes in the graph.'),
  domain: str('Material domain, e.g. Surface, PostProcess, UI.'),
  blendMode: str('Blend mode, e.g. Opaque, Masked, Translucent.'),
  twoSided: bool('Whether the material renders two-sided.'),
  shadingModel: str('Its shading model (DefaultLit, Unlit, ...), or FromMaterialExpression when a graph node picks it. domain, blendMode, twoSided and shadingModel of a MaterialInstance are as its parent and its own overrides leave them. No light shades an Unlit one.'),
  propertyOverrides: refObj('MaterialInstance: the base properties it overrides (blendMode, shadingModel, twoSided), each only when overridden.'),
  usages: arr('Material or MaterialInstance: the usage flags it draws with, by the names set_material_usage takes (SkeletalMesh, Nanite, MorphTargets, InstancedStaticMeshes, ...). A kind of mesh not listed draws the default material in Play and in a cooked game. An instance lists what it holds: its own flags from UE 5.8, its base material\'s before.'),
  description: str('Material function description.'),
  exposeToLibrary: bool('Whether a material function is exposed to the library.'),
  parameters: arrObj('Material parameters of every kind (name, type, nodeId). A texture parameter also carries texture (its default texture path, empty while none is set) and samplerType (Color, Normal, Masks, ...); a runtime virtual texture parameter carries its virtual texture under texture.'),
  inputs: arrObj('Material function inputs (name, type, nodeId).'),
  expressions: {
    type: 'array', description: 'With filter all (the default) or expressions: every node of the graph (nodeId, type: its class, desc, x, y); a parameter, function input or function output also has name, a Custom node code, inputCount and additionalOutputCount. A reply over its size may page: page.field alone when the largest list is enough (every other list then comes whole on each page), page.lists when every list pages in turn. One node too large for a reply of its own (a Custom node with long code) is still refused with RESULT_TOO_LARGE.',
    // The two a script cannot tell from the text (a capital inside a word is what it knows a field by): null on a node without them.
    items: { type: 'object', 'x-unreal-reflection-boundary': true, properties: { name: str('Of a parameter, function input or function output.'), code: str('Of a Custom node.') } },
  },
}, ['success']);

const M = '/Game/Materials/M_Base';
const MI = '/Game/Materials/MI_Base_Rusty';
const MF = '/Game/Materials/Functions/MF_HeightBlend';
const DONE = { success: true };

export const MATERIAL_PARAMS_RECORDS: readonly CapabilityRecordSource[] = [
  r('set_blend_mode', 'material', 'Set the blend mode of a material.', schema({ assetPath: MAT_OR_INSTANCE, blendMode: BLEND_MODE, save: SAVE }, ['assetPath', 'blendMode']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A material must become translucent, cut out (Masked) or additive instead of Opaque.'],
      whenNotToUse: ['Only a parameter of a material instance must change (use material.set_material_parameter).', 'A new material is being created with the blend mode already known (use material.create_material with blendMode).'],
      examples: [ex('Switch a material to masked blending', { assetPath: M, blendMode: 'Masked' }, DONE)] }),
  r('set_shading_model', 'material', 'Set the shading model of a material.', schema({ assetPath: MAT_OR_INSTANCE, shadingModel: SHADING_MODEL, save: SAVE }, ['assetPath', 'shadingModel']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A surface needs a different shading model, such as DefaultLit, Unlit, Subsurface, ClearCoat or Hair.'],
      whenNotToUse: ['Only a parameter of a material instance must change (use material.set_material_parameter).', 'A new material is being created with the shading model already known (use material.create_material with shadingModel).'],
      examples: [ex('Use the default lit shading model', { assetPath: M, shadingModel: 'DefaultLit' }, DONE)] }),
  r('set_translucency_lighting_mode', 'material', 'Set how a translucent material is lit.', schema({ assetPath: MAT, translucencyLightingMode: TRANSLUCENCY_LIGHTING_MODE, save: SAVE }, ['assetPath', 'translucencyLightingMode']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A translucent surface (glass, water, a wet film, an overlay) must show specular highlights and per-pixel lighting (SurfacePerPixelLighting) instead of the flat volumetric lighting translucency gets by default.'],
      whenNotToUse: ['The material is opaque or masked: the mode only lights translucency.', 'The target is a material instance: the mode belongs to its parent material.'],
      examples: [ex('Light a glass material per pixel', { assetPath: M, translucencyLightingMode: 'SurfacePerPixelLighting' }, DONE)] }),
  r('set_material_domain', 'material', 'Set the material domain of a material.', schema({ assetPath: MAT, materialDomain: MATERIAL_DOMAIN, save: SAVE }, ['assetPath', 'materialDomain']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A material must change domain, for example between Surface, DeferredDecal, PostProcess and UI.'],
      whenNotToUse: ['The target is a material instance: the domain belongs to its parent material (find it with material.get_material_info).', 'A new material is being created with the domain already known (use material.create_material with materialDomain).'],
      examples: [ex('Keep a material in the surface domain', { assetPath: M, materialDomain: 'Surface' }, DONE)] }),
  r('compile_material', 'material', 'Compile a material and report its compile errors.', schema({ assetPath: MAT, materialPath: MAT_ALIAS, save: SAVE }, [], ['assetPath', 'materialPath']), COMPILE_OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['The compile errors of an edited graph must be read; a material that fails to compile renders as the default material.', 'Graph edits left the asset unsaved, so it must be compiled and saved.'],
      whenNotToUse: ['A property or parameter was just set (material.set_material_property and material.set_material_parameter already recompile).', 'Domain, blend mode or node counts are wanted rather than compile errors (use material.get_material_info).'],
      examples: [ex('Compile after editing the graph', { assetPath: M }, DONE)] }),
  r('get_material_info', 'material', 'Read a material or material function (domain, blend mode, shading model, parameters, node count), or a material instance (its parent, its parameter overrides, the static switches among them, and the base properties it overrides: blend mode, shading model, two-sided). A material or instance also lists the usage flags it draws with (usages: SkeletalMesh, Nanite, MorphTargets, ...).', schema({ assetPath: MAT, materialPath: MAT_ALIAS, ...INFO_FILTERS }, [], ['assetPath', 'materialPath']), MATERIAL_INFO_OK, READ, READ_POLICY, LOW,
    { whenToUse: ['An existing material must be understood before editing: node ids, parameter names, wiring, domain and blend mode, or the parent and overrides of an instance.', 'Whether a material or instance carries a usage flag (skeletal mesh, Nanite, morph targets) must be read without changing it.'],
      whenNotToUse: ['Shading model, sampler counts or the instances of a parent are wanted (use asset.query_asset lookup=material_stats or asset.list kind=material_instances).'],
      examples: [ex('Read a material\'s configuration', { assetPath: M }, { success: true, assetType: 'Material', nodeCount: 4, domain: 'Surface', blendMode: 'Opaque', twoSided: false })] }),
  r('set_two_sided', 'material', 'Set the two-sided flag on a material.', schema({ assetPath: MAT_OR_INSTANCE, value: bool('Two-sided value: true renders both faces, false only the front.'), save: SAVE }, ['assetPath', 'value']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['Both faces of a mesh must render, as with leaves, cloth or thin sheets.'],
      whenNotToUse: ['Only a parameter of a material instance must change (use material.set_material_parameter).'],
      examples: [ex('Render a material from both sides', { assetPath: M, value: true }, DONE)] }),
  r('set_material_usage', 'material', 'Give a material, or from UE 5.8 a material instance (before 5.8 its base material holds the flags), a usage flag (SkeletalMesh, InstancedStaticMeshes, SplineMesh, Nanite, NiagaraSprites and the rest), or take one away with value false, and save it unless save is false (saved). A material draws on that kind of mesh only with the flag: the editor sets a missing one as a mesh registers but never saves it, and an instance assigned only at run time (a Set Material node) is never flagged at all, so Play and a packaged game draw the default material there. On a base material the instances already loaded take the change at once (instancesRefreshed). The reply reads the flag back (value, changed, flagOwner); refused while Play runs (EDITOR_STATE_MISMATCH) and for an unknown usage (INVALID_ENUM, listing them).', schema({ assetPath: MAT_OR_INSTANCE, usage: str('Usage name: SkeletalMesh, InstancedStaticMeshes, SplineMesh, Nanite, MorphTargets, NiagaraSprites, NiagaraRibbons, NiagaraMeshParticles, GeometryCache, Clothing, and the others the engine has; the bUsedWith property name works too.'), value: bool('true (default) sets the flag, false clears it.'), save: SAVE }, ['assetPath', 'usage']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A material or instance set at run time on a skeletal mesh, an instanced mesh, a spline mesh or a Nanite mesh draws as the default material in Play.', 'A face or another part a morph target moves goes to the default material once the morph plays (MorphTargets).', 'system_control validate_assets materialUsage lists a missing or unsaved flag.'],
      whenNotToUse: ['The blend mode, shading model, domain or two-sided flag must change (the other materialProperty values).'],
      examples: [ex('Let an outfit colour draw on skinned characters', { assetPath: M, usage: 'SkeletalMesh' }, DONE)] }),
  r('add_function_input', 'material', 'Add a function input to a material function.', schema({ assetPath: MATFN, inputName: str('Name of the new pin: an input (input) or output (output); a name the function already has is NAME_TAKEN.'), inputType: str('input only: Scalar, Vector2, Vector3 (default), Vector4, Texture2D, TextureCube, Bool or MaterialAttributes (Float1 to Float4 work too); another type is refused. An output takes the type of what is wired into it.'), x: num('Node X position (preferred spelling; posX is the fallback).'), y: num('Node Y position (preferred spelling; posY is the fallback).') }, ['assetPath', 'inputName']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A material function needs an input pin (scalar, vector, Texture2D, TextureCube, Bool or MaterialAttributes) that callers wire into.'],
      whenNotToUse: ['The asset is a base material; only material functions take input or output pins (a material result goes to Main with material.connect_nodes).', 'The function does not exist yet (use material.create_material with kind=function).'],
      examples: [ex('Add a scalar height input', { assetPath: MF, inputName: 'Height', inputType: 'Scalar', x: -400, y: 0 }, DONE)] }),
  r('add_function_output', 'material', 'Add a function output to a material function.', schema({ assetPath: MATFN, inputName: str('Output name.'), x: num('Node X position (preferred spelling; posX is the fallback).'), y: num('Node Y position (preferred spelling; posY is the fallback).') }, ['assetPath', 'inputName']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A material function needs a named result pin so a graph can wire its result out.'],
      whenNotToUse: ['The asset is a base material; only material functions take input or output pins (a material result goes to Main with material.connect_nodes).', 'The function does not exist yet (use material.create_material with kind=function).'],
      examples: [ex('Add the blended result output', { assetPath: MF, inputName: 'Result', x: 400, y: 0 }, DONE)] }),
  r('use_material_function', 'material', 'Insert a material function reference into a material graph.', schema({ materialPath: MAT, functionPath: str('Material function /Game path.'), x: num('Node X position (preferred spelling; posX is the fallback).'), y: num('Node Y position (preferred spelling; posY is the fallback).') }, ['materialPath', 'functionPath']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A reusable material function must be called from a material or another function as a single node.'],
      whenNotToUse: ['The function does not exist yet (use material.create_material with kind=function).', 'The function needs another input or output pin (use material.add_function_io).'],
      examples: [ex('Reference a blend function from a material', { materialPath: M, functionPath: MF, x: -200, y: 500 }, DONE)] }),
  r('get_material_function_info', 'material', 'Retrieve information about a material function.', schema({ assetPath: MATFN, materialPath: MAT_ALIAS, ...INFO_FILTERS }, [], ['assetPath', 'materialPath']), OK, READ, READ_POLICY, LOW,
    { whenToUse: ['A material function must be understood before calling or editing it: its inputs, outputs, description and library exposure.'],
      whenNotToUse: ['The materials that call the function must be found (use asset.inspect_asset with lookup=dependencies and referencers=true).'],
      examples: [ex('Read a function\'s inputs and outputs', { assetPath: MF }, DONE)] }),
  r('set_scalar_parameter_value', 'material', 'Set a scalar parameter to value (a number): on a material instance an override of its parent (a name the parent does not publish is PARAMETER_NOT_FOUND, listing those it does), on a base material the parameter node\'s default (refused while the material is open in its editor). Saved unless save is false (saved).', schema({ assetPath: MINST, parameterName: str('Parameter name.'), value: num('Scalar value.'), save: SAVE }, ['assetPath', 'parameterName', 'value']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A float parameter such as roughness, opacity or a speed must change on an instance or as a base material default.'],
      whenNotToUse: ['The parameter is not on the base material yet (add it there with asset.edit_material_instance edit=add_parameter or material.add_material_node).'],
      examples: [ex('Override roughness on an instance', { assetPath: MI, parameterName: 'Roughness', value: 0.8 }, DONE)] }),
  r('set_vector_parameter_value', 'material', 'Set a vector (colour) parameter to value, {r, g, b, a} or [r, g, b, a]: on a material instance an override of its parent (a name the parent does not publish is PARAMETER_NOT_FOUND, listing those it does), on a base material the parameter node\'s default (refused while the material is open in its editor). Saved unless save is false (saved).', schema({ assetPath: MINST, parameterName: str('Parameter name.'), value: { description: 'Vector value.' }, save: SAVE }, ['assetPath', 'parameterName', 'value']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A color or vector parameter such as a tint must change; value takes an rgba object or an array of at least three numbers.'],
      whenNotToUse: ['The parameter is not on the base material yet (add it there with asset.edit_material_instance edit=add_parameter or material.add_material_node).'],
      examples: [ex('Tint an instance rust-orange', { assetPath: MI, parameterName: 'BaseTint', value: [0.55, 0.27, 0.1, 1] }, DONE)] }),
  r('set_texture_parameter_value', 'material', 'Set a texture parameter to the texture at texturePath: on a material instance an override of its parent (a name the parent does not publish is PARAMETER_NOT_FOUND, listing those it does), on a base material the parameter node\'s default (refused while the material is open in its editor). Saved unless save is false (saved).', schema({ assetPath: MINST, parameterName: str('Parameter name.'), texturePath: str('Texture /Game path.'), save: SAVE }, ['assetPath', 'parameterName', 'texturePath']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A texture parameter must point at a different texture asset (texturePath).'],
      whenNotToUse: ['The parameter is not on the base material yet (add it there with asset.edit_material_instance edit=add_parameter or material.add_material_node).', 'The texture asset itself needs other compression or LOD settings (use texture.configure_texture).'],
      examples: [ex('Swap the base colour texture', { assetPath: MI, parameterName: 'BaseColor', texturePath: '/Game/Textures/T_Rust' }, DONE)] }),
  r('add_landscape_layer', 'material', 'Create the landscape layer info asset (the weight layer a landscape material paints) for a layer name, beside the material or in path.', schema({ materialPath: str('Landscape material the layer belongs to; the layer info asset is created in its folder unless path is given.'), layerName: str('Layer name.'), path: str('Folder for the layer info asset, e.g. /Game/Landscape/Layers (overrides the material folder).'), hardness: num('Layer hardness, 0-1 (default 0.5).'), physicalMaterialPath: str('Physical material the layer applies, e.g. /Game/Physics/PM_Grass.'), noWeightBlend: bool('Exclude the layer from weight blending (default false).'), save: SAVE }, ['materialPath', 'layerName']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A landscape weight layer needs its layer info asset, with hardness, physical material and weight-blend option, so it can be painted.'],
      whenNotToUse: ['The material needs a layer blend node that lists the layers (use material.configure_layer_blend).', 'The landscape must be painted with the layer (use build_environment.edit_landscape with edit=paint_landscape_layer).'],
      examples: [ex('Add a grass weight-blended layer', { materialPath: '/Game/Materials/Landscape/M_Landscape', layerName: 'Grass' }, DONE)] }),
  r('configure_layer_blend', 'material', 'Add a Landscape Layer Blend node to a landscape material, listing the paint layers in order (layers; the first previews at full weight), each with its blend: weight, height or alpha. Every call adds a new node, at x, y (default 0, 0); wire its output with connect_nodes (nodeId). An unknown blend type is refused. The material recompiles and is saved unless save is false (saved).', schema({ materialPath: MAT, layers: arrObj('The paint layers, in order, each { name } or { name, blendType } to give that layer its own blend.'), blendType: str('Blend for the layers that do not name one: LB_WeightBlend (default), LB_HeightBlend or LB_AlphaBlend (Weight, Height or Alpha work too).'), x: num('Node X position of the layer blend node.'), y: num('Node Y position of the layer blend node.'), save: SAVE }, ['materialPath', 'layers']), OK, WRITE, WRITE_POLICY, LOW,
    { whenToUse: ['A landscape material needs a Landscape Layer Blend node listing its paint layers, each with a weight, height or alpha blend.', 'All named layers must be added to one blend node in one call (layers takes [{name, blendType}] or plain names).'],
      whenNotToUse: ['Layer info assets for the layers must be created (use material.add_material_node with nodeKind=landscape_layer).', 'A finished material must be assigned to a landscape (use build_environment.sculpt with sculptOp=material).'],
      examples: [ex('Weight-blend the landscape layers', { materialPath: '/Game/Materials/Landscape/M_Landscape', layers: [{ name: 'Grass' }, { name: 'Rock' }, { name: 'Snow', blendType: 'LB_HeightBlend' }], blendType: 'LB_WeightBlend' }, DONE)] })
];
