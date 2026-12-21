// A Blueprint variable's default given as an object or a list (a map, a struct, an array) is written on the class
// default object and the Blueprint is compiled. The write keeps the old value to put back when it is refused, and that
// copy is destroyed through the variable's property: after the compile, which rebuilds the class's properties,
// destroying it read freed memory. A map of 130 entries took the editor down (a map of two happened not to). The copy
// lives in a block of its own that ends before the compile.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = readFileSync(
  'plugins/EngineWire/Source/EngineWire/Private/Domains/Blueprint/Variables/McpBPVariableObjectDefault.cpp', 'utf8').replace(/\r\n/gu, '\n');

describe('a variable default written before a compile', () => {
  const apply = source.slice(source.indexOf('bool McpApplyVariableDefault('));
  const kept = apply.indexOf('const FKept Kept(Property, CDO);');
  const compile = apply.indexOf('McpSafeCompileBlueprint(Blueprint);');

  it('keeps the old value in a block of its own', () => {
    expect(kept).toBeGreaterThan(-1);
    // Opened for the copy alone: the line before it is the block's own brace and comment.
    expect(apply.slice(0, kept)).toMatch(/\{\s*(?:\/\/[^\n]*\n\s*)+$/u);
  });

  it('lets go of it before the compile rebuilds the property it is destroyed through', () => {
    expect(compile).toBeGreaterThan(kept);
    expect(apply.slice(kept, compile)).toMatch(/FollowDefault\(CDO, Property, Changed\);\s*\}\s*FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified\(Blueprint\);\s*$/u);
    // One compile, and it is the one after the block.
    expect(apply.match(/McpSafeCompileBlueprint\(Blueprint\);/gu)).toHaveLength(1);
  });
});
