/**
 * Source contracts for struct edits: a change to a user-defined struct compiles it and rebuilds every Blueprint, struct
 * and DataTable that uses it, so a caller held to paths is refused before anything changes when one of those lies
 * outside its paths.
 *
 * EngineWire.PathGate.StructReach proves the judgment (StructEditReachesOutsideCaller); these fail if a handler that
 * changes or compiles a struct stops asking it before its first change, or if a new place starts changing structs
 * without being looked at here.
 */

import { readFileSync, readdirSync, statSync } from 'node:fs';
import { join, relative, resolve } from 'node:path';
import { describe, expect, it } from 'vitest';
import { sliceBetween } from './plugin-contract-fixtures.js';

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
  `${STRUCTS}/McpAssetStructsSeedTests.cpp`,
  `${STRUCTS}/McpAssetStructsShared.h`,
];

function sources(dir: string): string[] {
  return readdirSync(dir).flatMap((name) => {
    const full = join(dir, name);
    if (statSync(full).isDirectory()) return name === 'Tests' ? [] : sources(full);
    return /\.(?:cpp|h)$/u.test(name) ? [relative(privateRoot, full).replace(/\\/gu, '/')] : [];
  });
}

describe('a struct edit is judged for a caller held to paths before it changes anything', () => {
  it.each(HANDLERS)('%s (%s) asks before its first change', (file, start, end) => {
    const handler = sliceBetween(code(file), start, end);
    const check = handler.search(CHECK);
    const write = handler.search(WRITE);
    expect(handler.length).toBeGreaterThan(0);
    expect(check).toBeGreaterThanOrEqual(0);
    expect(write).toBeGreaterThan(check);
  });

  it('every place that changes or compiles a struct is one of the handlers above or makes the struct itself', () => {
    const editing = sources(privateRoot).filter((file) => {
      const source = code(file);
      // The judgment itself only reads.
      return SWEEP.test(source) && !file.endsWith('McpAssetStructsReach.cpp');
    });
    const known = new Set([...HANDLERS.map(([file]) => file), ...NO_EXISTING_STRUCT]);
    expect(editing.filter((file) => !known.has(file)).sort()).toEqual([]);
  });
});
