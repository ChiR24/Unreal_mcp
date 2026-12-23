// run_script's (+ a b) added numbers and joined text. A script that tried (+ (list 1 2) (list 3)) was stopped with
// "takes two numbers here", so what two reads found could not go to one loop or one call. + now joins two lists, and
// what it joins, text too, is counted against the value limit before it is made: thirty lines that each doubled a text
// outgrew what a string holds, and the editor was gone.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const scripts = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/Scripts/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('+ on two lists in a script', () => {
  const values = scripts('McpScriptValues.cpp');
  const run = scripts('McpScriptRun.cpp');

  it('joins them in order', () => {
    const apply = values.slice(values.indexOf('TSharedPtr<FJsonValue> Apply(const FString& Op'));
    expect(apply).toContain('A->Type == EJson::Array && B->Type == EJson::Array');
    expect(apply).toMatch(/Joined = A->AsArray\(\);\s*Joined\.Append\(B->AsArray\(\)\);/u);
  });

  it('counts what it joins, text too, before it is made, so doubling one cannot run away', () => {
    expect(run).toMatch(/HeadIs\(Expr, TEXT\("\+"\)\) \? SizeOf\(Args\[0\]\) \+ SizeOf\(Args\[1\]\) : 0;\s*if \(Nodes > MaxValueNodes\)\s*\{\s*return Fail\(Expr\.Line, TEXT\("SCRIPT_BUDGET"\), ValueTooBig\(\)\);\s*\}\s*Out = Apply\(Head, Args\[0\], Args\[1\]\);/u);
    expect(run).toContain('Sizes.Add(Out, Nodes);');
    expect(values).toContain('Type == EJson::String ? 1 + Value->AsString().Len() / 16 : 1;');
  });

  it('is described where the script parameter is', () => {
    const record = readFileSync('src/tools/catalog/capabilities/records/system-control/scripts.ts', 'utf8');
    expect(record).toContain('joins two lists into one in order');
    expect(run).toContain('(+ also joins text, or two lists; / never divides by 0)');
  });
});
