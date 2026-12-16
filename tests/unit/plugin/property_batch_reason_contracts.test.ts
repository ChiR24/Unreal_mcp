// One property read or written on several objects (inspect get_property / set_property objectPaths) answers each that
// failed with its reason. Ten objects of one class that lack the property each gave the same three lines: a reason
// several share is written out once.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (name: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/Property/${name}`, 'utf8').replace(/\r\n/gu, '\n');

describe('a property read or write over several objects', () => {
  it('writes a shared reason out for the first target of a read, and names that target for the others', () => {
    const get = read('McpPropObjectGet.cpp');
    expect(get).toContain('const FString *Said = SaidFor.Find(Reply.Message);');
    expect(get).toContain('Said ? FString::Printf(TEXT("The same as for %s."), **Said) : Reply.Message');
    expect(get).toContain('if (!Said) SaidFor.Add(Reply.Message, Path);');
  });

  it('says a shared reason once in a refused write, after the names it holds for', () => {
    const set = read('McpPropObjectSetBatch.cpp');
    expect(set).toContain('Out.Message = Out.bSuccess ? Done : Reasons(Failed);');
    expect(set).toContain('Lines.Add(FString::Join(Names, TEXT(", ")) + TEXT(": ") + One.Value);');
    expect(set).not.toMatch(/Failed\.Add\(FString::Printf/u);
  });
});
