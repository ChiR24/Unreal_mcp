// get_material_info named each parameter of a material (name, type, node id) without the value it starts from, so
// learning a material's defaults took one node read per parameter. A scalar, vector or static switch parameter now
// says its default in that list, written as an instance's override of it is.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const info = readFileSync(
  'plugins/EngineWire/Source/EngineWire/Private/Domains/MaterialAuthoring/Queries/McpMatGetMatInfo.cpp',
  'utf8',
).replace(/\r\n/gu, '\n');

describe('the parameter list of get_material_info', () => {
  const row = info.slice(info.indexOf('void AddTextureParameterFields('), info.indexOf('void SendMaterialInstanceInfo('));

  it('gives a scalar, a vector and a static switch parameter its default', () => {
    expect(row).toContain('Row->SetNumberField(TEXT("defaultValue"), McpHandlerUtils::ReadableFloat(Scalar->DefaultValue));');
    expect(row).toContain('Row->SetObjectField(TEXT("defaultValue"), McpHandlerUtils::LinearColorToJson(Vector->DefaultValue));');
    expect(row).toContain('Row->SetBoolField(TEXT("defaultValue"), Switch->DefaultValue != 0);');
  });

  it('is written for every parameter the material has', () => {
    expect(info).toMatch(/if \(Expr->HasAParameterName\(\)\) \{[\s\S]*?AddTextureParameterFields\(Expr, ParamObj\);\s*ParamsArray\.Add\(/u);
  });
});
