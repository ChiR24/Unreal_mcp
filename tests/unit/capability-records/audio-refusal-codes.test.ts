// The audio compilers' records name every code their handlers answer with: in the summary or in the text of the field
// the refusal is about (records/manage-audio, refusals.ts for the phrases they share). The table is each action's
// handler path read through (Domains/Audio): the world it reads (McpAudioEditorWorldOrReply, McpAudioOwnLevelOrReply),
// its inputs, the outputs it writes (McpAudioOutputs over McpCheckOwnOutputPath) and the renders it plays
// (McpMetaSoundRender). Every code a handler folder holds, and every code of a shared helper file its actions call (the
// render, the stem reader), is in its actions' rows, so a new refusal fails here until the record names it. Two helpers
// are read by hand, as their files also serve other actions: McpAudioResolve (the world rows, WORLD and LEVELS) and
// Foundation's McpCheckOwnOutputPath (OUTPUT).

import { readFileSync, readdirSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

import type { CapabilityRecord } from '../../../src/tools/catalog/capabilities/model.js';
import { capabilityIndex } from '../support/capability-index.js';

const AUDIO = join('plugins', 'EngineWire', 'Source', 'EngineWire', 'Private', 'Domains', 'Audio');

const WORLD = ['NO_WORLD', 'NO_EDITOR'];
const LEVELS = [...WORLD, 'PATH_NOT_PERMITTED'];
const OUTPUT = ['ENGINE_CONTENT', 'PATH_NOT_PERMITTED', 'INVALID_PATH', 'ASSET_EXISTS', 'UNSAVED_CHANGES', 'PACKAGE_ERROR', 'CREATE_FAILED'];
const SOLVE = ['INVALID_ARGUMENT', 'ACTOR_NOT_FOUND', 'ASSET_NOT_FOUND', 'PATH_NOT_PERMITTED', 'SOLVE_FAILED'];
const STEMS = ['INVALID_ARGUMENT', 'ASSET_NOT_FOUND', 'PATH_NOT_PERMITTED', 'ANALYSIS_FAILED'];
const SURVEY = ['INVALID_ARGUMENT', 'ASSET_NOT_FOUND', 'NO_LISTENERS', 'NO_ANCHORS'];

const CODES: Readonly<Record<string, readonly string[]>> = {
  compile_acoustics: [...LEVELS, 'INVALID_ARGUMENT', ...OUTPUT, 'SPAWN_FAILED', 'SAVE_FAILED'],
  audit_acoustics: [...LEVELS, 'INVALID_ARGUMENT'],
  bake_impulse_response: [...LEVELS, 'INVALID_ARGUMENT', ...OUTPUT, 'BAKE_FAILED', 'SPAWN_FAILED', 'SAVE_FAILED'],
  audit_impulse_response: [...LEVELS, 'INVALID_ARGUMENT'],
  compile_impact_sound: [...WORLD, ...SOLVE, ...OUTPUT, 'WRITE_FAILED', 'RENDER_FAILED', 'SAVE_FAILED'],
  audit_impact_sound: [...WORLD, ...SOLVE, 'RENDER_FAILED'],
  analyze_music: STEMS,
  compile_adaptive_music: [...STEMS, ...OUTPUT, 'WRITE_FAILED', 'RENDER_FAILED', 'PROOF_FAILED', 'SAVE_FAILED'],
  audit_adaptive_music: [...STEMS, 'RENDER_FAILED'],
  play_adaptive_music: [...LEVELS, 'ASSET_NOT_FOUND', 'INVALID_ARGUMENT', 'NOT_AVAILABLE', 'CREATE_FAILED'],
  set_music_state: [...WORLD, 'ACTOR_NOT_FOUND', 'INVALID_ARGUMENT', 'PATH_NOT_PERMITTED'],
  compile_soundscape: [...LEVELS, ...SURVEY, 'SOLVER_UNAVAILABLE', 'NO_CANDIDATES', 'TIMEOUT', 'NO_PLACEMENT', ...OUTPUT, 'SAVE_FAILED', 'SPAWN_FAILED'],
  audit_soundscape: [...LEVELS, ...SURVEY],
  compile_sweeteners: [...LEVELS, 'INVALID_ARGUMENT', 'ASSET_NOT_FOUND', ...OUTPUT, 'WRITE_FAILED', 'RENDER_FAILED', 'SPAWN_FAILED', 'SAVE_FAILED'],
  audit_sweeteners: [...LEVELS, 'INVALID_ARGUMENT', 'ASSET_NOT_FOUND', 'RENDER_FAILED'],
  play_sweeteners: [...LEVELS, 'INVALID_ARGUMENT', 'ASSET_NOT_FOUND', 'ACTOR_NOT_FOUND', 'NOT_AVAILABLE', 'INVALID_STATE'],
};

// The handler folders (their tests left out) and the actions each serves. A compiled-out handler's
// NOT_SUPPORTED_IN_VERSION is never reached through the gateway: the record's availability.compiled refuses it first
// (FEATURE_UNAVAILABLE).
const FOLDERS: readonly { readonly files: RegExp; readonly actions: readonly string[] }[] = [
  { files: /^Acoustics\/(?!Tests\/)(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_acoustics', 'audit_acoustics'] },
  { files: /^Convolution\/(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['bake_impulse_response', 'audit_impulse_response'] },
  { files: /^Modal\/(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_impact_sound', 'audit_impact_sound'] },
  { files: /^Music\/(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['analyze_music', 'compile_adaptive_music', 'audit_adaptive_music', 'play_adaptive_music', 'set_music_state'] },
  { files: /^Soundscape\/McpSoundscape(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_soundscape', 'audit_soundscape'] },
  { files: /^Soundscape\/McpSweetener(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_sweeteners', 'audit_sweeteners', 'play_sweeteners'] },
  { files: /^Outputs\/(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_acoustics', 'bake_impulse_response', 'compile_impact_sound', 'compile_adaptive_music', 'compile_soundscape', 'compile_sweeteners'] },
  // Shared helpers, with the actions that call them: the offline render (and its voices), and the stem reader the
  // sweeteners read their one-shots with.
  { files: /^(?:McpMetaSoundRender|Render\/)(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_impact_sound', 'audit_impact_sound', 'compile_adaptive_music', 'audit_adaptive_music', 'compile_sweeteners', 'audit_sweeteners'] },
  { files: /^Music\/McpMusicRead(?!.*Tests\.cpp$).*\.cpp$/u, actions: ['compile_sweeteners', 'audit_sweeteners'] },
];
const COMPILED_OUT = 'NOT_SUPPORTED_IN_VERSION';
// A code is a TEXT literal of capitals, digits and underscores (TIMEOUT as well as NO_WORLD); these are the ones the
// folders hold that are not codes: the acoustic measures a convolution rule names.
const NOT_CODES = new Set(['EDT', 'C80']);

// The record's summary and every description in its input schema (the field a refusal is about).
function recordText(record: CapabilityRecord): string {
  const texts: string[] = [record.discovery.summary];
  const walk = (node: unknown): void => {
    if (Array.isArray(node)) {
      node.forEach(walk);
    } else if (node && typeof node === 'object') {
      for (const [key, value] of Object.entries(node)) {
        if (key === 'description' && typeof value === 'string') texts.push(value);
        else walk(value);
      }
    }
  };
  walk(record.schemas.input);
  return texts.join('\n');
}

describe('audio compiler records', () => {
  it('name every code their handlers answer with', () => {
    const index = capabilityIndex();
    const missing: string[] = [];
    for (const [action, codes] of Object.entries(CODES)) {
      const record = index.byId.get(`manage_audio.${action}`);
      expect(record, action).toBeDefined();
      const text = record ? recordText(record) : '';
      for (const code of new Set(codes)) {
        if (!new RegExp(`\\b${code}\\b`, 'u').test(text)) missing.push(`${action}: ${code}`);
      }
    }
    expect(missing).toEqual([]);
  });

  it('list every code their handler folders hold', () => {
    const files = readdirSync(AUDIO, { recursive: true, encoding: 'utf8' }).map((file) => file.split('\\').join('/'));
    const unlisted: string[] = [];
    for (const folder of FOLDERS) {
      const listed = new Set(folder.actions.flatMap((action) => CODES[action] ?? []));
      const read = files.filter((file) => folder.files.test(file));
      expect(read.length, String(folder.files)).toBeGreaterThan(0);
      for (const file of read) {
        for (const match of readFileSync(join(AUDIO, file), 'utf8').matchAll(/TEXT\("([A-Z][A-Z0-9]*(?:_[A-Z0-9]+)*)"\)/gu)) {
          const code = match[1] ?? '';
          if (code.length > 2 && code !== COMPILED_OUT && !NOT_CODES.has(code) && !listed.has(code)) unlisted.push(`${file}: ${code}`);
        }
      }
    }
    expect(unlisted).toEqual([]);
  });

  it('answer NO_WORLD only where the action reads the level', () => {
    // analyze, compile and audit of adaptive music read stems and write or play an asset: no world is asked for.
    const music = readFileSync(join(AUDIO, 'Music', 'McpMusicHandlers.cpp'), 'utf8');
    const world = music.indexOf('McpAudioOwnLevelOrReply(Self, Socket, RequestId)');
    expect(world).toBeGreaterThan(music.indexOf('if (bPlay || bState)'));
    expect(music.match(/McpAudio(?:OwnLevel|EditorWorld)OrReply\(/gu)).toHaveLength(2);
  });
});
