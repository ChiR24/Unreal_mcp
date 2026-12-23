/**
 * Source contracts for struct edits: a change to a user-defined struct compiles it and rebuilds every Blueprint, struct
 * and DataTable that uses it, so a caller held to paths is refused before anything changes when one of those lies
 * outside its paths.
 *
 * EngineWire.PathGate.StructReach proves the judgment (StructEditReachesOutsideCaller); these fail if a handler that
 * changes or compiles a struct stops asking it before its first change, or if a new place starts changing structs
 * without being looked at here.
 */

import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { productSources, sliceBetween } from './plugin-contract-fixtures.js';

const privateRoot = resolve(process.cwd(), 'plugins/EngineWire/Source/EngineWire/Private');
const strip = (source: string): string => source.replace(/\/\*[\s\S]*?\*\//gu, ' ').replace(/\/\/[^\n]*/gu, ' ');
const code = (file: string): string => strip(readFileSync(join(privateRoot, file), 'utf8'));
const STRUCTS = 'Domains/AssetWorkflow/Structs';

// What changes or compiles a user-defined struct, and with it everything that uses the struct.
const STRUCT_WRITE = [
  String.raw`FStructureEditorUtils::(?:AddVariable|RemoveVariable|RenameVariable|ChangeVariableType|ChangeVariableDefaultValue|MoveVariable|SetMetaData|ChangeVariableTooltip|ChangeTooltip|CompileStructure|OnStructureChanged)\s*\(`,
  String.raw`\b(?:FinishStructEdit|McpRefreshStructDependents|ApplyParsedStructMembers|ApplyStructMemberTooltipAndMetadata|RestoreStructMembers|DropSeededMember)\s*\(`,
];
const SWEEP = new RegExp(STRUCT_WRITE.join('|'), 'u');
// In a handler, also the delete or rename of the struct's asset, which breaks or repoints what uses it.
const WRITE = new RegExp([...STRUCT_WRITE, String.raw`\b(?:McpDeleteAssetAndFile|RenameWithSettingsFollow)\s*\(`].join('|'), 'u');
const CHECK = /\b(?:LoadStructForEditOrReply|RefuseStructEditReachingOutside|StructEditReachesOutsideCaller)\s*\(/u;

// Each handler that changes an existing struct, as the slice of its file that holds it.
const HANDLERS: ReadonlyArray<readonly [string, string, string]> = [
  [`${STRUCTS}/McpAssetStructsMembersAddRemove.cpp`, 'Lower == TEXT("add_struct_member")', 'Lower == TEXT("remove_struct_member")'],
  [`${STRUCTS}/McpAssetStructsMembersAddRemove.cpp`, 'Lower == TEXT("remove_struct_member")', 'Lower == TEXT("rename_struct_member")'],
  [`${STRUCTS}/McpAssetStructsMembersAddRemove.cpp`, 'Lower == TEXT("rename_struct_member")', 'Lower == TEXT("set_struct_member_type")'],
  [`${STRUCTS}/McpAssetStructsMembersAddRemove.cpp`, 'Lower == TEXT("set_struct_member_type")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsMembersBatch.cpp`, 'bool AddStructMembersFromArray(', '\u0000'],
  [`${STRUCTS}/McpAssetStructsMembersEdit.cpp`, 'Lower == TEXT("reorder_struct_members")', 'Lower == TEXT("set_struct_member_default")'],
  [`${STRUCTS}/McpAssetStructsMembersEdit.cpp`, 'Lower == TEXT("set_struct_member_default")', 'Lower == TEXT("set_struct_member_metadata")'],
  [`${STRUCTS}/McpAssetStructsMembersEdit.cpp`, 'Lower == TEXT("set_struct_member_metadata")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsImport.cpp`, 'Lower == TEXT("import_struct")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsAssetOpsRefresh.cpp`, 'Lower == TEXT("refresh_struct_dependencies")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsAssetOpsRename.cpp`, 'Lower == TEXT("rename_struct")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsAssetOpsDelete.cpp`, 'Lower == TEXT("delete_struct")', '\u0000'],
  [`${STRUCTS}/McpAssetStructsAnalysisUsage.cpp`, 'bool HandleStructAnalysisRecompile(', '\u0000'],
  ['Domains/AssetWorkflow/DataTables/McpAssetDataTableLifecycle.cpp', 'void BindDataTableRowStruct(', '=== create_row_struct ==='],
];

// Files that change structs only where no other content can use them yet (a struct this call makes) or that hold the
// shared steps the handlers above call after their check.
const NO_EXISTING_STRUCT = [
  `${STRUCTS}/McpAssetStructsHelpers.cpp`,
  `${STRUCTS}/McpAssetStructsLifecycle.cpp`,
  `${STRUCTS}/McpAssetStructsRefresh.cpp`,
  `${STRUCTS}/McpAssetStructsRestore.cpp`,
  `${STRUCTS}/McpAssetStructsSeed.cpp`,
  `${STRUCTS}/McpAssetStructsShared.h`,
];

const OWN = 'EngineWire/Source/EngineWire/Private/';
// The main module's own sources, tests left out, named from its Private/.
const sources = (): string[] => productSources().filter((file) => file.startsWith(OWN)).map((file) => file.slice(OWN.length));

describe('a struct edit is judged for a caller held to paths before it changes anything', () => {
  it.each(HANDLERS)('%s (%s) asks before its first change', (file, start, end) => {
    const handler = sliceBetween(code(file), start, end);
    const check = handler.search(CHECK);
    const write = handler.search(WRITE);
    expect(handler.length).toBeGreaterThan(0);
    expect(check).toBeGreaterThanOrEqual(0);
    expect(write).toBeGreaterThan(check);
  });

  it('reads the same referencers on disk as the refresh that loads and rebuilds them', () => {
    // The refresh takes every referencer the registry has, one that only keeps a soft reference too.
    const plain = /\.GetReferencers\(\s*FAssetIdentifier\([^;]*?\),\s*\w+\);/u;
    expect(sliceBetween(code(`${STRUCTS}/McpAssetStructsHelpers.cpp`), 'void ForEachReferencingAsset(', '\n}\n')).toMatch(plain);
    expect(sliceBetween(code(`${STRUCTS}/McpAssetStructsReach.cpp`), 'bool McpStructUsedOutsideOnDisk(', '\n}\n')).toMatch(plain);
  });

  it('every place that changes or compiles a struct is one of the handlers above or makes the struct itself', () => {
    const editing = sources().filter((file) => {
      const source = code(file);
      // The judgment itself only reads.
      return SWEEP.test(source) && !file.endsWith('McpAssetStructsReach.cpp');
    });
    const known = new Set([...HANDLERS.map(([file]) => file), ...NO_EXISTING_STRUCT]);
    expect(editing.filter((file) => !known.has(file)).sort()).toEqual([]);
  });
});
