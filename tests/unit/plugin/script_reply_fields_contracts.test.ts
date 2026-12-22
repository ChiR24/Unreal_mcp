// Of seven scripts refused in two days, four had run half-way when a line read a field the step's reply "has not got":
// p.alreadyPaused, which stood there as p.details.alreadyPaused (a field the contract does not declare is folded under
// details), and w.message, which some replies hold as a field and some do not. A script now finds a field wherever the
// contract puts it, and every step's message.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const scripts = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/Scripts/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a field a script reads from a step\'s reply', () => {
  const values = scripts('McpScriptValues.cpp');
  const path = values.slice(values.indexOf('TSharedPtr<FJsonValue> ReadPath('), values.indexOf('} // namespace ScriptValueParts'));

  it('is found under details, or beside it when it has moved out', () => {
    expect(path).toContain('if (!Next.IsValid() && Own->TryGetObjectField(TEXT("details"), Folded)) Next = (*Folded)->TryGetField(Part);');
    expect(path).toContain('if (!Next.IsValid() && Outer.IsValid() && Parts[Step - 1] == TEXT("details")) Next = Outer->TryGetField(Part);');
    // the field itself goes first: neither place hides what the path names
    expect(path.indexOf('Next = Own->TryGetField(Part);')).toBeLessThan(path.indexOf('TryGetObjectField(TEXT("details"), Folded)'));
  });

  it('stops the script when neither place has it, naming the fields there are', () => {
    expect(path).toContain('TEXT("%s has no %s%s")');
    expect(path).toContain('TEXT("; it has: %s.")');
  });

  it('is there as message for every step, a field of that name kept', () => {
    const call = scripts('McpScriptCall.cpp');
    expect(call).toMatch(/if \(!Reply\.Message\.IsEmpty\(\) && !Fields->HasField\(TEXT\("message"\)\)\)\s*\{\s*Fields->SetStringField\(TEXT\("message"\), Reply\.Message\);/u);
  });
});

describe('a play screenshot with its widgets', () => {
  it('says that the window is minimised, and how to bring it back, before Slate is asked for its pixels', () => {
    const layer = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Domains/Ui/McpUiScreenshotWidgetLayer.cpp', 'utf8');
    expect(layer).toContain('Window->IsWindowMinimized()');
    expect(layer).toContain('restore_editor_window');
    expect(layer.indexOf('Window->IsWindowMinimized()')).toBeLessThan(layer.indexOf('Slate.TakeScreenshot('));
  });
});
