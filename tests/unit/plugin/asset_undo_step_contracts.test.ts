// Edits of a mesh, a texture, an input mapping and the AI assets called Modify() with no transaction open, which records
// nothing: they left no undo step, so undo took back the call before them. Each is handed one now.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private/Domains';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the undo step of an asset edit', () => {
  it('is handed over for a mesh before it is changed, and leaves its source geometry out', () => {
    const step = read('AssetWorkflow/Optimization/McpMeshEditStep.h');
    expect(step).toMatch(/for \(UObject\* Object : \{Asset, Static \? static_cast<UObject\*>\(Static->GetBodySetup\(\)\) : nullptr\}\)/u);
    expect(step).toMatch(/Object->SetFlags\(RF_Transactional\);\s*Object->Modify\(false\);/u);
    expect(step).not.toContain('RecordAsset');
    const before: ReadonlyArray<readonly [string, string, string]> = [
      ['AssetWorkflow/Optimization/McpAssetMeshCollision.cpp', 'const FMcpMeshHandOver Step(Mesh, TEXT("set collision"));', 'BodySetup->AggGeom.EmptyElements();'],
      ['AssetWorkflow/Optimization/McpAssetMeshBuild.cpp', 'const FMcpMeshHandOver Step(Mesh, TEXT("set build settings"));', 'Mesh->GetSourceModel(Lod).BuildSettings = Next;'],
      ['AssetWorkflow/Optimization/McpAssetNanite.cpp', 'const FMcpMeshHandOver Step(StaticMesh, TEXT("set Nanite"));', 'Settings.bEnabled = bEnable;'],
      ['AssetWorkflow/Optimization/McpAssetLODs.cpp', 'const FMcpMeshHandOver Step(Mesh, TEXT("generate LODs"));', 'McpHandlerUtils::ApplyProgressiveLods(Mesh, NumLODs)'],
      ['AssetWorkflow/Optimization/McpAssetLODs.cpp', 'const FMcpMeshHandOver Step(Skeletal, TEXT("generate LODs"));', 'ApplySkeletalLodsForMcp(Skeletal,'],
      ['AssetWorkflow/Materials/McpAssetMeshMats.cpp', 'const FMcpMeshHandOver Step(Asset, TEXT("set materials"));', 'ApplySlotStructure(Slots, Payload, Refused, RefusalLines);'],
      ['AssetWorkflow/Materials/McpAssetMeshMatsMany.cpp', 'const FMcpMeshHandOver Step(Asset, TEXT("set materials"));', 'Usage = ApplyAssignments(Slots, Assignments);'],
    ];
    for (const [file, hand, change] of before) {
      const text = read(file);
      expect(text.indexOf(hand), file).toBeGreaterThan(-1);
      expect(text.indexOf(hand), file).toBeLessThan(text.indexOf(change));
    }
  });

  it('is handed over for a texture\'s settings and an input asset\'s mappings, triggers and modifiers', () => {
    const texture = read('Texture/McpTextureSettings.cpp');
    expect(texture.indexOf('const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Texture: ") + SubAction), Texture);')).toBeGreaterThan(-1);
    const input = read('Input/McpInputHandlers.cpp');
    const hand = input.indexOf('const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Input: ") + SubAction), EditedInputAsset(SubAction, Payload));');
    expect(hand).toBeGreaterThan(input.indexOf('HandleCreateInputMappingContext('));
    expect(hand).toBeLessThan(input.indexOf('HandleAddInputMapping('));
    // A mapping switched on in the running game is no edit of the asset.
    expect(input).toContain('SubAction == TEXT("enable_input_mapping")');
  });

  it('is handed over for the AI assets and a controller\'s components by the AI dispatcher', () => {
    const ai = read('AI/McpAIHandlers.cpp');
    for (const action of ['add_eqs_generator', 'add_eqs_context', 'add_eqs_test', 'configure_test_scoring', 'add_state_tree_state',
      'add_state_tree_transition', 'configure_state_tree_task', 'add_smart_object_slot', 'configure_slot_behavior', 'configure_mass_entity']) {
      expect(ai, action).toMatch(new RegExp(`\\{TEXT\\("${action}"\\), TEXT\\("[a-zA-Z]+Path"\\)\\}`, 'u'));
    }
    expect(ai).toContain('const FMcpBlueprintHandOver ComponentStep(EditedComponentsOwner(SubAction, Payload), SubAction, &McpRecordComponents);');
    const run = ai.indexOf('return (*Handler)(this, RequestId, Payload, RequestingSocket);');
    expect(ai.indexOf('const FMcpOwnTransaction::FHandOver AssetStep(')).toBeLessThan(run);
  });
});
