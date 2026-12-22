// options.select and options.omit warn on a path that matched nothing. The warning stopped there, so a caller that
// guessed actors.label on a reply whose rows hold name had to send the call again unshaped to read the row's fields.
// The warning now names the fields found where the path stops: the data's, an object's, or the rows of a list.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const request = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/MCP/Execute/Request/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a select or omit path that matched nothing', () => {
  const select = request('McpExecuteSelect.cpp');
  const keep = request('McpExecuteSelectKeep.cpp');

  it('ends its warning with the fields found where the path stops', () => {
    expect(select).toContain('matched nothing in the reply\'s data.%s"), Key, *Paths[Index],');
    expect(select).toContain('*FieldsAt(Data, Paths[Index])');
    expect(keep).toContain('TEXT(" The data holds: %s.")');
    expect(keep).toContain('TEXT(" Each \'%s\' row holds: %s.")');
    expect(keep).toContain('TEXT(" \'%s\' holds: %s.")');
  });

  it('reads select against the data and omit against what select left', () => {
    expect(select).toContain('WarnUnmatched(TEXT("select"), Selected, Matched, Data, OutputSchema, OutWarnings);');
    expect(select).toMatch(/const TSharedPtr<FJsonObject> Before = Shaped->AsObject\(\);[^\n]*\n\s*Shaped = Prune\(/u);
    expect(select).toContain('WarnUnmatched(TEXT("omit"), Omitted, Matched, Before, OutputSchema, OutWarnings);');
  });

  it('does not name the reply\'s own success and message as data', () => {
    expect(keep).toMatch(/if \(Where\.IsEmpty\(\)\)\s*\{\s*Names\.Remove\(TEXT\("success"\)\);[^\n]*\n\s*Names\.Remove\(TEXT\("message"\)\);/u);
  });

  it('names at most twelve fields and says nothing where there is none to name', () => {
    expect(keep).toContain('const int32 More = FMath::Max(0, Names.Num() - 12);');
    expect(keep).toMatch(/if \(Names\.Num\(\) == 0\)\s*\{\s*return FString\(\);/u);
  });

  it('is no warning when the contract declares the field and another path matched: its absence is the answer', () => {
    // tests.errors, there only for a test that failed, was 15 of the 48 such warnings of a week
    expect(select).toContain('if (!Matched.Contains(Index) && (Matched.Num() == 0 || !Declares(Schema, Paths[Index])))');
    expect(keep).toMatch(/while \(Here\.IsValid\(\) && Here->TryGetObjectField\(TEXT\("items"\), Items\)\)/u);
    expect(readFileSync('plugins/EngineWire/Source/EngineWire/Private/MCP/Gateway/McpNativeGatewayExecuteReceiptBuild.cpp', 'utf8'))
      .toContain('McpExecuteSelect::Apply(Context.Shape, Canonical, Shaped.GatewayWarnings, OutputSchema);');
  });
});
