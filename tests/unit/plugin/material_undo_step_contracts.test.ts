// A material graph edit (a node added, wired, moved or deleted) changed the material outside any transaction: the
// call left no undo step, the next undo took back the call before it, and a failed script's rollback left the nodes
// in place. Every edit handler loads its material through one macro, and that macro now opens one undo step.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const domain = 'plugins/EngineWire/Source/EngineWire/Private/Domains/MaterialAuthoring';
const read = (file: string): string => readFileSync(`${domain}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('an edit of a material or material function graph', () => {
  it('is one undo step from the moment its handler has the material', () => {
    const shared = read('McpMatPrivate.h');
    const macro = shared.slice(shared.indexOf('#define LOAD_EDITABLE_MATERIAL_OR_FUNCTION_OR_RETURN()'));
    const body = macro.slice(0, macro.indexOf('\n\n'));
    expect(body).toContain('McpRefuseEngineMaterialEdit(Bridge, RequestId, Socket, HostOuter)');
    expect(body).toContain('const FMcpMaterialEditStep MaterialEditStep(HostOuter, Payload)');
    // After the refusal: engine content that may not be edited opens no step.
    expect(body.indexOf('McpRefuseEngineMaterialEdit(')).toBeLessThan(body.indexOf('FMcpMaterialEditStep'));
  });

  it('records the host, its editor-only data and every expression, marking nothing dirty', () => {
    const step = read('McpMatEditStep.cpp');
    expect(step).toContain('Host->Modify(false);');
    // Where the graph lives differs by engine version, so the object is named by a Core/Compatibility macro.
    expect(step).toMatch(/if \(UObject\* Data = Material \? MCP_MATERIAL_GRAPH_HOLDER\(Material\) : MCP_MATERIAL_GRAPH_HOLDER\(Function\)\)\s*\{\s*Data->Modify\(false\);/u);
    expect(step).not.toContain('ENGINE_MINOR_VERSION');
    expect(step).toMatch(/MCP_GET_MATERIAL_EXPRESSIONS\(Material\) : MCP_GET_FUNCTION_EXPRESSIONS\(Function\)\)\)\s*\{\s*if \(Expression\)\s*\{\s*Expression->Modify\(false\);/u);
    expect(step).not.toMatch(/->Modify\(\);/u);
  });

  it('is titled by the action, so undo says what it took back', () => {
    const step = read('McpMatEditStep.cpp');
    expect(step).toContain('Payload->TryGetStringField(TEXT("subAction"), Action);');
    expect(step).toContain('TEXT("Material: ") + Action');
  });
});

// A parameter's value (a material's default or an instance's override) and a material property (blend mode, shading
// model, two-sided) were written with no undo step either: the property writers called Modify(), which records
// nothing outside a transaction. Each is now a step that ends before the recompile and the save.
describe('a material parameter value or property edit', () => {
  it('records a material instance by itself: it has no graph', () => {
    const step = read('McpMatEditStep.cpp');
    const guard = step.indexOf('if (!Host)');
    const record = step.indexOf('Host->Modify(false);');
    const graphOnly = step.indexOf('if (!Material && !Function)');
    expect(guard).toBeGreaterThan(-1);
    expect(record).toBeGreaterThan(guard);
    expect(graphOnly).toBeGreaterThan(record);
  });

  it('is a step around a parameter default on a material and around an override on an instance', () => {
    const values = read('Parameters/McpMatParamValue.cpp');
    expect(values).toMatch(/const FMcpMaterialEditStep EditStep\(BaseMaterial, Payload\);\s*bDefaultSet = Writer\.SetDefault\(BaseMaterial, Name, Available\);\s*\}/u);
    expect(values).toMatch(/const FMcpMaterialEditStep EditStep\(Instance, Payload\);\s*Writer\.SetOverride\(Instance, Name\);\s*Instance->PostEditChange\(\);\s*\}/u);
    // Ended before the save.
    expect(values.indexOf('const FMcpMaterialEditStep EditStep(Instance, Payload);')).toBeLessThan(values.indexOf('bSave && McpSafeAssetSave(Instance)'));
  });

  it('is a step around a property edit, ended before the recompile and the save', () => {
    const properties = read('Properties/McpMatSetMatEnum.cpp');
    expect(properties.match(/const FMcpMaterialEditStep EditStep\(Target, Payload\);/gu)).toHaveLength(2);
    expect(properties).toMatch(/const FMcpMaterialEditStep EditStep\(Target, Payload\);[^\n]*\n\s*Target->Modify\(\);\s*if \(Instance\) \{\s*Setter->Override\(Instance, Value\);\s*\} else \{\s*Setter->Apply\(Cast<UMaterial>\(Target\), Value\);\s*\}\s*\}\s*TSharedPtr<FJsonObject> Result = FinishPropertyEdit\(/u);
  });
});
