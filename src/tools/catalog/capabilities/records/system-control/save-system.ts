/**
 * Save system records (2): compile_save_system writes a versioned SaveGame schema with its migration and the owner's
 * save and load functions; audit_save_system proves one against golden saves of every earlier version.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../shared/play-test-props.js';

const PT = 'system_control';
const FAMILY = 'save-games';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const SAVE_GAME_PATH = { type: 'string', description: 'The SaveGame Blueprint, such as /Game/Core/SG_Profile (made from SaveGame when missing).' } as const;
const OWNER_PATH = { type: 'string', description: 'The Blueprint whose variables are saved (a Game Instance, a player character, any Blueprint holding the state): it gets SaveGameState and LoadGameState.' } as const;
const AUDIT_FIELDS = {
  verdict: { type: 'string', description: 'pass, fail, or unproven (no failure, but a version has no golden save to migrate from).' },
  saveGamePath: { type: 'string' },
  version: { type: 'integer', description: 'The schema version the class is at.' },
  fields: { type: 'array', items: { ...BOUNDARY, description: '{name, type, renamedFrom}.' } },
  migrationFields: { type: 'array', items: { type: 'string' }, description: 'Names renamed away that stay on the class, under Migration, because older saves load into them.' },
  history: { type: 'array', items: { ...BOUNDARY, description: '{version, fields, renames ["Old -> New"]}.' } },
  goldenSaves: { type: 'array', items: { ...BOUNDARY, description: '{version, fields, migrated, mismatches}: each golden save loaded into the class as it is now and migrated.' } },
  missingGoldenSaves: { type: 'array', items: { type: 'integer' }, description: 'Versions with no golden save on disk.' },
  goldenSaveDir: { type: 'string', description: 'Tests/SaveFixtures/<the SaveGame\'s package path>: v<N>.sav and v<N>.json, to keep under source control.' },
  slots: { type: 'array', items: { ...BOUNDARY, description: '{slot, version, migrates}: saves of this class in Saved/SaveGames, migrated in memory.' } },
  owner: { type: 'string', description: 'With ownerPath: the owner checked.' },
  slotUsers: { type: 'array', items: { type: 'string' }, description: 'With ownerPath: every other Blueprint that saves or loads through the owner\'s slot and user index, and with which SaveGame class.' },
  failed: { type: 'integer' },
  rules: { ...BOUNDARY, description: 'schema, portable, roundtrip, migration, guarded, owner, slot and slots, each {checked, failed}.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
} as const;

export const SAVE_SYSTEM_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT,
    action: 'audit_save_system',
    domain: 'project',
    family: FAMILY,
    topics: ['check save compatibility', 'old saves still load', 'save migration test', 'savegame version check', 'save file broke after update'],
    summary: 'Prove a SaveGame schema made by compile_save_system, writing nothing. Rules: schema (its history reads; every field, and every old name older saves load into, is on the class with its type; MigrateSave is there); portable (no field holds a hard object reference, which no later session resolves); roundtrip (every field, set, survives a save to bytes and back); migration (the golden save of every earlier version, loaded into the class as it is now and migrated by its own MigrateSave, holds what the history says each field must: renamed values carried and converted, newer fields at their defaults, old names cleared, stamped with the current version; the current golden save reads back as written); guarded (a save stamped by a newer build is refused, not misread); owner (with ownerPath: SaveGameState writes every field and LoadGameState reads every one back); slot (with ownerPath: no other Blueprint saves or loads another SaveGame class through the owner\'s slot and user index (its Save Game to Slot and Load Game from Slot nodes, Async ones included), since each would write over the other\'s saves; slotUsers lists every other Blueprint on that slot); slots (every save of this class in Saved/SaveGames migrates, in memory). Golden saves are read from Tests/SaveFixtures/<the SaveGame\'s package path>, or from the folder earlier compiles named for the SaveGame alone while every save in it is this class\'s. Refused: NOT_COMPILED (no schema), NOT_FOUND, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A game update changed what is saved, and saves from earlier builds must still load correctly.', 'Before shipping a build: every save field must persist and migrate.'],
    whenNotToUse: ['Making or changing the schema: compile_save_system.', 'Reading or editing one slot: list_save_games, edit_save_game.'],
    inputProps: { saveGamePath: SAVE_GAME_PATH, ownerPath: OWNER_PATH },
    required: ['saveGamePath'],
    outputProps: AUDIT_FIELDS,
    effect: 'read',
    costLatency: 'interactive',
    exampleInput: { action: 'audit_save_system', saveGamePath: '/Game/Core/SG_Profile', ownerPath: '/Game/Core/BP_GameInstance' },
  }),
  buildCoreRecord({
    parentTool: PT,
    action: 'compile_save_system',
    domain: 'project',
    family: FAMILY,
    topics: ['save game system', 'save and load game', 'savegame versioning', 'save migration', 'rename save field', 'persist player progress', 'save slot blueprint', 'schema migration'],
    summary: 'Make a game\'s saving and loading, versioned so later builds still read earlier saves. The fields ({name, type, source, renamedFrom, default}; type defaults to the owner\'s variable\'s) become the SaveGame Blueprint\'s variables, and the schema\'s history is kept on it: when the fields change, the next version records the change. A renamed field (renamedFrom, the previous version\'s name) is migrated, converted when its type changes (numbers, bools, names, texts and strings into each other, vectors, rotators, transforms and colors into strings); a number may change type in place; a dropped field\'s old values are discarded; a name an earlier version used for something else is refused (SCHEMA_CONFLICT), as is a change no conversion covers. MigrateSave, written onto the SaveGame as plain nodes, steps an older save up one version at a time and refuses one from a newer build; the old names stay on the class, under Migration, since an old save can only load into its own names. With ownerPath, the owner gets SaveSlotName, SaveUserIndex, SaveGameState (fills a new save from its variables, stamps the version, writes the slot) and LoadGameState (reads the slot, migrates it, copies the fields back), each returning Success; autoLoad and autoSave call them on BeginPlay and EndPlay (an Actor) or Init and Shutdown (a Game Instance). Every compile writes this version\'s golden save (Tests/SaveFixtures/<the SaveGame\'s package path>/v<N>.sav, so two SaveGames of one name keep their own) for later audits, moving this class\'s golden saves there from the folder earlier compiles named for the SaveGame alone (a warning says so); re-runnable; compiled and saved. Proved by audit_save_system (proof, verdict). With keepPlayTest and autoLoad, an Actor owner that is the one in the open level (placed, or the player\'s pawn) is also kept as a Play test of the level: in the running game it holds the values it was placed with, so with autoSave every later run proves the round trip through the slot and the migration (kept only while no slot is on disk yet). With ownerPath, the slot and user index are checked against every other Blueprint that saves or loads through them (the Blueprints that reference a SaveGame Blueprint, read for their Save Game to Slot and Load Game from Slot nodes, Async ones included; a slot used only from C++ is not seen): one using another SaveGame class refuses the compile (SLOT_IN_USE, nothing written, the reply names it), since two classes in one slot write over each other\'s saves and each load of the other\'s fails its cast; one using this SaveGame is named in a warning, since the last to save wins. Refused: SCHEMA_CONFLICT, OWNER_MISMATCH (a source missing or of another type), INVALID_ARGUMENT, NOT_A_SAVEGAME, BLUEPRINT_NOT_FOUND, SCHEMA_UNREADABLE, SLOT_IN_USE, GOLDEN_SAVE_FAILED.',
    whenToUse: ['A game must save and load progress, settings or a profile.', 'Saved data changes in an update (a field renamed, retyped, added or dropped) and old saves must keep working.'],
    whenNotToUse: ['Checking an existing schema: audit_save_system.', 'Reading or changing one slot on disk: list_save_games, edit_save_game.'],
    inputProps: {
      saveGamePath: SAVE_GAME_PATH,
      ownerPath: OWNER_PATH,
      fields: {
        type: 'array',
        minItems: 1,
        maxItems: 200,
        items: {
          type: 'object',
          properties: {
            name: { type: 'string', description: 'The field in the save.' },
            type: { type: 'string', description: 'Bool, Byte, Int, Int64, Double, String, Name, Text, Vector, Rotator, Transform, LinearColor, Struct:<path>, Enum:<path>, SoftObject:<class>, Class:<class>, Array:<T>, Set:<T>, Map:<K>,<V> (default the owner\'s variable\'s).' },
            source: { type: 'string', description: 'The owner\'s variable it saves (default its name).' },
            renamedFrom: { type: 'string', description: 'The previous version\'s field it continues: old saves\' values move into it, converted if the type changed.' },
            default: { type: 'string', description: 'Its default, as text.' },
          },
          required: ['name'],
          additionalProperties: false,
        },
        description: 'What is saved, in full: a field left out is dropped from the next version.',
      },
      slotName: { type: 'string', description: 'The slot the owner saves to and loads from (default Save).' },
      userIndex: { type: 'integer', minimum: 0, description: 'The user index it saves under (default 0).' },
      autoLoad: { type: 'boolean', description: 'Load on BeginPlay (an Actor) or Init (a Game Instance). Default false.' },
      autoSave: { type: 'boolean', description: 'Save on EndPlay (an Actor) or Shutdown (a Game Instance). Default false.' },
      ...PLAY_TEST_IN,
    },
    required: ['saveGamePath', 'fields'],
    outputProps: {
      ...AUDIT_FIELDS,
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or unproven.' },
      proof: { ...BOUNDARY, description: 'audit_save_system on what was written.' },
      versionChanged: { type: 'boolean', description: 'This compile made a new version.' },
      changes: { type: 'array', items: { type: 'string' }, description: 'What the new version changed (added, renamed, retyped, dropped).' },
      goldenSave: { type: 'string', description: 'This version\'s golden save.' },
      slotName: { type: 'string' },
      ownerPath: { type: 'string' },
      schema: { ...BOUNDARY, description: 'The SaveGame Blueprint\'s write: compiled, saved, variables, functions.' },
      ownerReport: { ...BOUNDARY, description: 'The owner\'s write: compiled, saved, variables, functions, hooks.' },
      ...PLAY_TEST_OUT,
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent' },
    costLatency: 'interactive',
    costResources: 'medium',
    exampleInput: { action: 'compile_save_system', saveGamePath: '/Game/Core/SG_Profile', ownerPath: '/Game/Core/BP_GameInstance', fields: [{ name: 'Gold', renamedFrom: 'Coins' }, { name: 'BestTime' }], autoLoad: true },
  }),
];
