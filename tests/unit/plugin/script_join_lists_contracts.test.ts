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
  const lists = scripts('McpScriptLists.cpp');

  it('joins them in order', () => {
    const apply = values.slice(values.indexOf('TSharedPtr<FJsonValue> Apply(const FString& Op'));
    expect(apply).toContain('A->Type == EJson::Array && B->Type == EJson::Array');
    expect(apply).toMatch(/Joined = A->AsArray\(\);\s*Joined\.Append\(B->AsArray\(\)\);/u);
  });

  it('counts what it joins, text too, before it is made, so doubling one cannot run away', () => {
    const fold = lists.slice(lists.indexOf('bool FRunner::Fold('), lists.indexOf('bool FRunner::Range('));
    expect(fold).toContain('int64 Nodes = SizeOf(Args[0]);');
    // Operand by operand.
    expect(fold).toMatch(/Nodes \+= SizeOf\(Args\[At\]\);\s*if \(HeadIs\(Expr, TEXT\("\+"\)\) && Nodes > MaxValueNodes\)\s*\{\s*return Fail\(Expr\.Line, TEXT\("SCRIPT_BUDGET"\), ValueTooBig\(\)\);\s*\}\s*Out = Apply\(Head, Out, Args\[At\]\);/u);
    expect(fold).toContain('Sizes.Add(Out, Nodes);');
    expect(values).toContain('Type == EJson::String ? 1 + Value->AsString().Len() / 16 : 1;');
  });

  it('is described where the script parameter is', () => {
    const record = readFileSync('src/tools/catalog/capabilities/records/system-control/scripts.ts', 'utf8');
    expect(record).toContain('joins two lists into one in order');
    expect(lists).toContain('(+ also joins text, or two lists; / never divides by 0)');
  });
});
