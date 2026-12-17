// The plugin builds in unity blobs, and which files share a blob changes whenever a source file is added or removed.
// Two files compiled only by the company they kept: the write barrier used the world helpers without their header,
// and the Datalog test kept a constant named Program in the blob-wide anonymous namespace, where a parameter of that
// name in the next file hides it (C4459, an error). One added file moved the blobs and the module stopped building.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('files that compiled only inside their unity blob', () => {
  it('the write barrier includes the world helpers it calls', () => {
    const barrier = source('Core/Security/McpWriteBarrier.cpp');
    expect(barrier).toContain('McpHandlerUtils::GetEditorWorldUnheld()');
    expect(barrier).toContain('#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"');
  });

  it('the Datalog test keeps its program in a namespace of its own', () => {
    const tests = source('Foundation/Datalog/McpDatalogTests.cpp');
    expect(tests).toContain('namespace McpDatalogTestData\n{');
    expect(tests).toContain('using namespace McpDatalogTestData;');
    expect(tests).not.toMatch(/\nnamespace\n\{/u);
  });
});
