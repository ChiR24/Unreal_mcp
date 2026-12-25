// What UStaticMesh::GetMeshDescription loads stays in memory until somebody clears it, and so does what an engine copy
// into a dynamic mesh reads. McpHandlerUtils::MeshSource lets it go again between calls, or NoteMeshSource right before
// such a call; a read that skips both fills the editor's memory mesh by mesh, and one closed at 47 GB.

import { readFileSync } from 'node:fs';
import { join } from 'node:path';

import { describe, expect, it } from 'vitest';

import { productSources } from './plugin-contract-fixtures.js';

/** A skeletal mesh's description is another class's: read only where weights and morph targets are, and by a groom. */
const skeletal = (file: string, line: string): boolean => file.includes('/Domains/Skeleton/') || line.includes('Skeletal->');

describe('a static mesh\'s source', () => {
  it('is loaded only through the helper that lets it go again', () => {
    const loose: string[] = [];
    for (const file of productSources().filter((name) => !name.endsWith('/McpHandlerUtilsMeshSource.cpp'))) {
      const lines = readFileSync(join('plugins', file), 'utf8').split(/\r?\n/u);
      lines.forEach((line, at) => {
        const loads = /(?:->|\.)GetMeshDescription\(|::CopyMeshFromStaticMesh\(/u.test(line) && !/^\s*\/\//u.test(line);
        if (loads && !skeletal(file, line) && !lines[at - 1]?.includes('NoteMeshSource(')) {
          loose.push(`${file}:${at + 1}`);
        }
      });
    }
    expect(loose).toEqual([]);
  });
});
