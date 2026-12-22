// An engine helper that warns before it goes on asks through a suppressable dialog. Every request runs unattended, where
// the editor cancels the window and the helper returns having changed nothing: set_variable_type on a variable any node
// read answered "Score is now Integer." for a Float, and rename_variable on one with a RepNotify function answered
// "Variable renamed successfully" under its old name.

import { readdirSync, readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

const root = 'plugins/EngineWire/Source';
const read = (file: string): string => readFileSync(join(root, file), 'utf8').replace(/\r\n/gu, '\n');

// The engine helpers that ask, and the dialog each asks with (the same names in every 5.x).
const ASKING = new Map([
  ['FBlueprintEditorUtils::ChangeMemberVariableType(', 'ChangeVariableType_Warning'],
  ['FBlueprintEditorUtils::RenameMemberVariable(', 'ChangeRepNotifyVariableName_Warning'],
]);

describe('an engine helper that asks before it changes a variable', () => {
  it('is called only where its warning is accepted for the call', () => {
    let calls = 0;
    for (const file of readdirSync(root, { recursive: true, encoding: 'utf8' }).filter((name) => name.endsWith('.cpp') && !name.includes('ThirdParty'))) {
      const text = read(file);
      for (const [helper, warning] of ASKING) {
        for (let at = text.indexOf(helper); at !== -1; at = text.indexOf(helper, at + 1)) {
          calls += 1;
          expect(text.slice(Math.max(0, at - 700), at), `${file}: ${helper}`).toContain(`const FMcpEngineWarningAccepted Accepted(TEXT("${warning}"))`);
        }
      }
    }
    expect(calls).toBeGreaterThanOrEqual(3);
  }, 60_000);

  it('answers with what the variable is afterwards, not with what was asked', () => {
    const retype = read('EngineWire/Private/Domains/Blueprint/Variables/McpBPRetypeReparent.cpp');
    expect(retype).toMatch(/if \(Blueprint->NewVariables\[Index\]\.VarType != Resolved\.PinType\) \{[\s\S]*?TEXT\("TYPE_NOT_CHANGED"\)/u);
    const rename = read('EngineWire/Private/Domains/Blueprint/Variables/McpBPVariableRemovalRename.cpp');
    expect(rename).toMatch(/FindNewVariableIndex\(Blueprint, FName\(\*NewName\)\) == INDEX_NONE\) \{[\s\S]*?TEXT\("RENAME_FAILED"\)/u);
  });

  it('keeps the RepNotify function a rename takes off the variable', () => {
    const rename = read('EngineWire/Private/Domains/Blueprint/Variables/McpBPVariableRemovalRename.cpp');
    expect(rename).toMatch(/const FName RepNotify = Blueprint->NewVariables\[Index\]\.RepNotifyFunc;[\s\S]*?RenameMemberVariable\(Blueprint, OldVarName, FName\(\*NewName\)\);\s*Blueprint->NewVariables\[Index\]\.RepNotifyFunc = RepNotify;/u);
  });

  it('puts the user\'s own setting back after the call', () => {
    const guard = read('EngineWire/Private/Foundation/Blueprint/McpEngineWarningAccepted.h');
    expect(guard).toMatch(/bHadSetting = GConfig->GetBool\(Section, Key, bWasSuppressed, GEditorPerProjectIni\);\s*GConfig->SetBool\(Section, Key, true, GEditorPerProjectIni\);/u);
    expect(guard).toMatch(/~FMcpEngineWarningAccepted\(\)\s*\{\s*if \(bHadSetting\)\s*\{\s*GConfig->SetBool\(Section, Key, bWasSuppressed, GEditorPerProjectIni\);\s*\}\s*else\s*\{\s*GConfig->RemoveKey\(Section, Key, GEditorPerProjectIni\);/u);
  });
});
