#!/usr/bin/env node
// manage_asset texture authoring options and export_texture. A vector icon is drawn in a viewBox (a shape outside it
// draws nothing, and a larger viewBox brings it in), marked forUI; a styled title is drawn with a colour gradient, an
// outline and a drop shadow, and refused when the outline and shadow leave no room or a colour is no colour; the icon
// is laid over a noise texture at a placement in base pixels; a render target refuses an alpha mode it does not know;
// and the icon is exported as png and jpg into the project (an extension that names no format, a path outside the
// project and an asset that is no texture are refused), then deleted. (tests/mcp-tools/core/texture-authoring.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/TextureAuthoring_${ts}`;
const ICON = `${FOLDER}/T_Icon`;
const ICON_WIDE = `${FOLDER}/T_IconWide`;
const NOISE = `${FOLDER}/T_Noise`;
const RT = `${FOLDER}/RT_Alpha`;
// export_texture's default file is Saved/TextureExports/<asset name>.png: a name of this run's own, so the default
// export and its cleanup never touch a file a developer exported.
const DEFAULT_EXPORT = `T_Default_${ts}`;
const EXPORT_DIR = `Saved/Exports/MCPTextureExport_${ts}`;
const R = 'structuredContent.result';
const SHAPES = [
  { type: 'circle', cx: 50, cy: 50, r: 30, fill: [1, 0.2, 0.1, 1], stroke: [1, 1, 1, 1], strokeWidth: 4 },
  { type: 'star', cx: 500, cy: 500, r: 40, fill: [1, 0.9, 0.2, 1] },
];
const title = (extra) => ({ action: 'create_text_texture', text: 'MCP', path: FOLDER, width: 512, height: 128, ...extra });

const testCases = [
  // === VECTOR ===
  { scenario: 'CREATE: create_vector_texture forUI in the default 100 x 100 viewBox', toolName: 'manage_asset', arguments: { action: 'create_vector_texture', outputPath: ICON, width: 64, height: 64, viewBox: { width: 100, height: 100 }, shapes: SHAPES, forUI: true }, expected: 'success', assertions: [
    { path: `${R}.shapes`, equals: 2, label: 'two shapes given' },
    { path: `${R}.shapesDrawn`, equals: 1, label: 'the star at (500, 500) lies outside the viewBox' },
    { path: `${R}.forUI`, equals: true, label: 'set up for UI' },
    { path: 'structuredContent.receipt.warnings.0', includes: 'outside the 100x100 viewBox', label: 'the missed shape is named' },
  ] },
  { scenario: 'CREATE: create_vector_texture in a 1000 x 1000 viewBox draws both', toolName: 'manage_asset', arguments: { action: 'create_vector_texture', outputPath: ICON_WIDE, width: 64, height: 64, viewBox: { width: 1000, height: 1000 }, shapes: SHAPES }, expected: 'success', assertions: [
    { path: `${R}.shapesDrawn`, equals: 2, label: 'both inside the larger viewBox' },
    { path: `${R}.forUI`, equals: false, label: 'not for UI by default' },
  ] },
  { scenario: 'ERROR: create_vector_texture with a viewBox of no width', toolName: 'manage_asset', arguments: { action: 'create_vector_texture', outputPath: `${FOLDER}/T_BadView`, viewBox: { width: 0, height: 100 }, shapes: SHAPES }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'viewBox', label: 'the viewBox is named' },
  ] },
  { scenario: 'ERROR: create_vector_texture with no shapes', toolName: 'manage_asset', arguments: { action: 'create_vector_texture', outputPath: `${FOLDER}/T_NoShapes`, shapes: [] }, expected: 'error|OUT_OF_RANGE', assertions: [
    { path: 'structuredContent.message', includes: '/shapes must have at least 1 item', label: 'shapes are required' },
  ] },
  { scenario: 'ERROR: create_vector_texture with a shape it does not know', toolName: 'manage_asset', arguments: { action: 'create_vector_texture', outputPath: `${FOLDER}/T_BadShape`, shapes: [{ type: 'blob', cx: 10, cy: 10 }] }, expected: 'error|INVALID_PARAMETER_VALUE', assertions: [
    { path: 'structuredContent.message', includes: 'allowed: circle | ellipse', label: 'the shape types listed' },
  ] },

  // === STYLED TEXT ===
  { scenario: 'CREATE: create_text_texture with a gradient, an outline and a drop shadow', toolName: 'manage_asset', arguments: title({ name: 'T_Title', color: [1, 0.9, 0.3, 1], colorTo: [0.9, 0.3, 0.1, 1], outlineColor: [0, 0, 0, 1], outlineWidth: 3, shadowColor: [0, 0, 0, 0.6], shadowOffset: [4, 4] }), expected: 'success', assertions: [
    { path: `${R}.saved`, equals: true, label: 'saved' },
    { path: `${R}.fontSize`, gte: 1, label: 'fitted inside the room the outline and shadow leave' },
    { path: `${R}.inkBounds`, exists: true, label: 'where the letters landed' },
  ] },
  { scenario: 'ERROR: create_text_texture whose outline and shadow leave no room', toolName: 'manage_asset', arguments: title({ name: 'T_TitleCramped', outlineWidth: 40, shadowOffset: [30, 30] }), expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'outlineWidth and shadowOffset leaves no room', label: 'the room is the reason' },
  ] },
  { scenario: 'ERROR: create_text_texture refuses a colorTo of two numbers', toolName: 'manage_asset', arguments: title({ name: 'T_TitleBadTo', colorTo: [1, 0] }), expected: 'error|INVALID_PARAMETER_TYPE' },
  { scenario: 'ERROR: create_text_texture refuses an outlineColor of words', toolName: 'manage_asset', arguments: title({ name: 'T_TitleBadOutline', outlineColor: ['black'], outlineWidth: 2 }), expected: 'error|INVALID_PARAMETER_TYPE' },
  { scenario: 'ERROR: create_text_texture refuses a shadowColor of five numbers', toolName: 'manage_asset', arguments: title({ name: 'T_TitleBadShadow', shadowColor: [0, 0, 0, 1, 1] }), expected: 'error|INVALID_PARAMETER_TYPE' },

  // === PLACEMENT ===
  { scenario: 'Setup: a noise base', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', outputPath: NOISE, width: 64, height: 64 }, expected: 'success' },
  { scenario: 'ACTION: combine_textures lays the icon at a placement on the base', toolName: 'manage_asset', arguments: { action: 'combine_textures', outputPath: `${FOLDER}/T_Badge`, baseTexture: NOISE, blendTexture: ICON, blendType: 'Normal', placement: { x: 8, y: 16, width: 24, height: 24 } }, expected: 'success', assertions: [
    { path: `${R}.placement.x`, equals: 8, label: 'at x 8' },
    { path: `${R}.placement.y`, equals: 16, label: 'and y 16' },
    { path: `${R}.placement.width`, equals: 24, label: 'scaled to 24 pixels' },
  ] },
  { scenario: 'ERROR: combine_textures placement outside the base', toolName: 'manage_asset', arguments: { action: 'combine_textures', outputPath: `${FOLDER}/T_BadgeOff`, baseTexture: NOISE, blendTexture: ICON, placement: { x: 100, y: 100, width: 8, height: 8 } }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'lies outside', label: 'outside the base' },
  ] },
  { scenario: 'ERROR: combine_textures placement without a height', toolName: 'manage_asset', arguments: { action: 'combine_textures', outputPath: `${FOLDER}/T_BadgeHalf`, baseTexture: NOISE, blendTexture: ICON, placement: { x: 0, y: 0, width: 8 } }, expected: 'error|MISSING_REQUIRED_PARAMETER', assertions: [
    { path: 'structuredContent.message', includes: "Missing required parameter 'height'", label: 'the missing field named' },
  ] },

  // === RENDER TARGET ALPHA ===
  { scenario: 'Setup: a render target', toolName: 'manage_asset', arguments: { action: 'create_render_target', name: 'RT_Alpha', packagePath: FOLDER, width: 64, height: 64 }, expected: 'success' },
  { scenario: 'ERROR: create_texture_from_render_target with an alpha mode it does not know', toolName: 'manage_asset', arguments: { action: 'create_texture_from_render_target', renderTargetPath: RT, alpha: 'translucent', outputPath: `${FOLDER}/T_FromRT` }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'alpha must be opaque', label: 'the modes listed' },
  ] },

  // === EXPORT ===
  { scenario: 'ACTION: export_texture as png into the project', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: ICON, outputFile: `${EXPORT_DIR}/icon.png` }, expected: 'success', assertions: [
    { path: `${R}.filePath`, includes: `MCPTextureExport_${ts}/icon.png`, label: 'written where asked' },
    { path: `${R}.width`, equals: 64, label: 'at its source size' },
    { path: `${R}.height`, equals: 64, label: 'both ways' },
    { path: `${R}.fileSize`, gte: 1, label: 'a file with bytes in it' },
  ] },
  { scenario: 'ACTION: export_texture as jpg at quality 80', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: NOISE, outputFile: `${EXPORT_DIR}/noise.jpg`, quality: 80 }, expected: 'success', assertions: [
    { path: `${R}.filePath`, includes: 'noise.jpg', label: 'the extension picks the format' },
    { path: `${R}.fileSize`, gte: 1, label: 'written' },
  ] },
  { scenario: 'ERROR: export_texture to an extension that names no format', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: ICON, outputFile: `${EXPORT_DIR}/icon.tga` }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'extension names the format', label: 'the formats listed' },
  ] },
  { scenario: 'ERROR: export_texture outside the project', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: ICON, outputFile: '/etc/mcp_icon.png' }, expected: 'error|TEXTURE_ERROR', assertions: [
    { path: 'structuredContent.message', includes: 'resolves outside it', label: 'refused, not written under the project' },
  ] },
  { scenario: 'ERROR: export_texture of an asset that is no texture', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: '/Engine/BasicShapes/Cube', outputFile: `${EXPORT_DIR}/cube.png` }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'no 2D texture', label: 'only a texture or render target' },
  ] },
  { scenario: 'READ: the exported jpg is handed back as a PNG image', toolName: 'system_control', arguments: { action: 'read_output_file', path: `${EXPORT_DIR}/noise.jpg` }, expected: 'success', assertions: [
    { path: `${R}.kind`, equals: 'picture', label: 'read as a picture' },
    { path: `${R}.asSaved`, equals: false, label: 'decoded, not the JPEG bytes' },
    { path: `${R}.mimeType`, equals: 'image/png', label: 'sent as PNG' },
  ] },
  { scenario: 'ACTION: export_texture as exr', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: ICON, outputFile: `${EXPORT_DIR}/icon.exr` }, expected: 'success' },
  { scenario: 'READ: the exported exr is handed back for display', toolName: 'system_control', arguments: { action: 'read_output_file', path: `${EXPORT_DIR}/icon.exr` }, expected: 'success', assertions: [
    { path: `${R}.sourceWidth`, equals: 64, label: 'its own size' },
    { path: `${R}.mimeType`, equals: 'image/png', label: 'sent as PNG' },
  ] },
  { scenario: 'Setup: a texture of its own for the default export', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', outputPath: `${FOLDER}/${DEFAULT_EXPORT}`, width: 32, height: 32 }, expected: 'success' },
  { scenario: 'ACTION: export_texture to its default file', toolName: 'manage_asset', arguments: { action: 'export_texture', assetPath: `${FOLDER}/${DEFAULT_EXPORT}` }, expected: 'success' },
  { scenario: 'READ: the default export is reached as an output file', toolName: 'system_control', arguments: { action: 'read_output_file', path: `Saved/TextureExports/${DEFAULT_EXPORT}.png` }, expected: 'success', assertions: [
    { path: `${R}.kind`, equals: 'picture', label: 'read as a picture' },
    { path: `${R}.asSaved`, equals: true, label: 'the PNG itself' },
  ] },
  { scenario: 'Cleanup: the exported files', toolName: 'system_control', arguments: { action: 'delete_output_file', paths: [`${EXPORT_DIR}/icon.png`, `${EXPORT_DIR}/noise.jpg`, `${EXPORT_DIR}/icon.exr`, `Saved/TextureExports/${DEFAULT_EXPORT}.png`] }, expected: 'success', assertions: [
    { path: `${R}.deletedCount`, equals: 4, label: 'all four exports deleted' },
  ] },
];

runToolTests('texture-authoring', testCases, { folder: FOLDER, absentOn: ['NO_RENDERER'] });
