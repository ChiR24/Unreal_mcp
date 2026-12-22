// remove_variable took the variables and their get and set nodes out of the Blueprint outside any transaction (the
// engine's RemoveMemberVariable records none: its caller does), so undo took back the call before it and nothing
// brought the variables back. rename_variable left a step for a variable (the engine's rename records its own) and
// none for a component (its rename records none: the Components panel wraps it). Both are one undo step now, as the
// step of add_variable is.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = readFileSync(
  'plugins/EngineWire/Source/EngineWire/Private/Domains/Blueprint/Variables/McpBPVariableRemovalRename.cpp', 'utf8').replace(/\r\n/gu, '\n');
const renameAt = source.indexOf('ActionMatchesPattern(TEXT("rename_variable"))');

describe('removing a Blueprint variable', () => {
  const remove = source.slice(source.indexOf('ActionMatchesPattern(TEXT("remove_variable"))'), renameAt);
  const step = remove.indexOf('FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Remove Variable")),');

  it('is one undo step that records the Blueprint before the first variable goes', () => {
    expect(step).toBeGreaterThan(-1);
    expect(remove.slice(step)).toMatch(/EMcpMutationDurability::EditorStateOnly, \{Blueprint\}\);\s*for \(const FString &Name : VarNames\) \{/u);
    expect(step).toBeLessThan(remove.indexOf('FBlueprintEditorUtils::RemoveMemberVariable(Blueprint, FName(*Name));'));
    // Every refusal is past by then: a name the Blueprint lacks removes nothing and opens no step.
    expect(remove.indexOf('TEXT("NOT_FOUND")')).toBeLessThan(step);
  });

  it('says so in its reply, and ends before the compile and the save', () => {
    expect(remove.slice(step)).toMatch(/Transaction\.DescribeInto\(Result\);\s*\}\s*McpSafeCompileBlueprint\(Blueprint\);\s*const bool bSaved = SaveLoadedAssetThrottled\(Blueprint\);/u);
  });
});

describe('renaming a Blueprint variable or component', () => {
  const rename = source.slice(renameAt);
  const step = rename.indexOf('FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Rename Variable")),');

  it('is one undo step for either kind, opened once the new name is known to be free', () => {
    expect(step).toBeGreaterThan(-1);
    expect(rename.indexOf('TEXT("NAME_CONFLICT")')).toBeLessThan(step);
    expect(rename.slice(step)).toMatch(/EMcpMutationDurability::EditorStateOnly, \{Blueprint\}\);\s*if \(Component\) \{\s*FBlueprintEditorUtils::RenameComponentMemberVariable\(Blueprint, Component, FName\(\*NewName\)\);\s*\} else \{/u);
    // The rename and the RepNotify function it puts back are in the step.
    const inside = rename.slice(step, rename.indexOf('Transaction.DescribeInto(Result);', step));
    expect(inside).toMatch(/FBlueprintEditorUtils::RenameMemberVariable\(Blueprint, OldVarName, FName\(\*NewName\)\);\s*Blueprint->NewVariables\[Index\]\.RepNotifyFunc = RepNotify;/u);
  });

  it('says so in its reply, and ends before the compile and the save', () => {
    expect(rename.slice(step)).toMatch(/Transaction\.DescribeInto\(Result\);\s*\}\s*McpSafeCompileBlueprint\(Blueprint\);\s*const bool bSaved = SaveLoadedAssetThrottled\(Blueprint\);/u);
  });
});
