// Edits of an audio asset that left no undo step: a MetaSound's nodes, links, inputs, outputs and literals (one or a whole
// batch), a Sound Cue's nodes and settings, a mix, an attenuation, a dialogue wave, an effect chain. Undo took back the
// call before them. The audio dispatcher hands one step over for each.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the undo step of an audio asset edit', () => {
  const dispatcher = read('Domains/AudioAuthoring/McpAudioAuthoringHandlers.cpp');
  const subject = dispatcher.slice(dispatcher.indexOf('static UObject* SubjectOfHandedStep('), dispatcher.indexOf('static TSharedPtr<FJsonObject> HandleAudioAuthoringRequest('));

  it('is handed over before any handler runs, for the asset the call names', () => {
    const hand = dispatcher.indexOf('const FMcpOwnTransaction::FHandOver Step(FText::FromString(TEXT("Audio: ") + SubAction), SubjectOfHandedStep(SubAction, Params));');
    expect(hand).toBeGreaterThan(-1);
    expect(hand).toBeLessThan(dispatcher.indexOf('HandleSoundCueAssetActions(SubAction, Params, Response)'));
    expect(hand).toBeLessThan(dispatcher.indexOf('HandleMetaSoundBatchAction(SubAction, Params, Response)'));
  });

  it('is none for a read, a new asset, or an edit that keeps a step of its own', () => {
    for (const prefix of ['create_', 'get_', 'list_', 'measure_', 'set_class_']) {
      expect(subject, prefix).toContain(`TEXT("${prefix}")`);
    }
    const classes = read('Domains/AudioAuthoring/McpAudioSoundClasses.cpp');
    expect(classes).toContain('const FMcpAssetEdit Edit(TEXT("Set Sound Class Properties")');
    expect(classes).toContain('const FMcpAssetEdit Edit(TEXT("Set Sound Class Parent")');
    // The edits that name their sounds with soundPath open their own step, and carry no assetPath to hand one for.
    for (const file of ['McpAudioLooping.cpp', 'McpAudioLoudness.cpp', 'McpAudioSubtitles.cpp', 'McpAudioVolume.cpp']) {
      expect(read(`Domains/AudioAuthoring/${file}`), file).toContain('const FMcpScopedEditorTransaction Transaction(');
    }
  });

  it('looks the asset up without a warning: the handler reports one that is not there', () => {
    expect(subject).toContain('LOAD_NoWarn | LOAD_Quiet');
  });

  it('records the asset with every object inside it, and marks nothing dirty', () => {
    const own = read('Foundation/McpOwnTransaction.h');
    const record = own.slice(own.indexOf('static void RecordAsset('), own.indexOf('struct FHandOver'));
    expect(record).toMatch(/Object->SetFlags\(RF_Transactional\);\s*Object->Modify\(false\);/u);
    expect(record).toMatch(/RecordObject\(Asset\);\s*ForEachObjectWithOuter\(Asset, RecordObject\);/u);
    expect(record).not.toMatch(/->Modify\(\);/u);
  });
});

// The engine registers a MetaSound's graph on undo only when the sound has an editor graph, which one made and edited
// here has not: its document was put back while it went on playing the edited graph (measured, 34 dB too quiet).
describe('a MetaSound after an undo or a redo', () => {
  const register = read('Domains/AudioAuthoring/MetaSound/McpMetaSoundRegister.cpp');

  it('has the graph it was put back to registered, whoever made the undo', () => {
    expect(register).toMatch(/if \(Event\.GetEventType\(\) == ETransactionObjectEventType::UndoRedo\)\s*\{\s*RegisterMetaSoundGraph\(Object\);/u);
    expect(register).toMatch(/FCoreUObjectDelegates::OnObjectTransacted\.Remove\(GTransactedHandle\);\s*GTransactedHandle = bWatch \? FCoreUObjectDelegates::OnObjectTransacted\.AddStatic\(&OnObjectTransacted\) : FDelegateHandle\(\);/u);
    const lifecycle = read('Core/Subsystem/EngineWireSubsystemLifecycle.cpp');
    expect(lifecycle.indexOf('McpAudioAuthoring::WatchMetaSoundUndo(true);')).toBeGreaterThan(-1);
    expect(lifecycle.indexOf('McpAudioAuthoring::WatchMetaSoundUndo(false);')).toBeGreaterThan(lifecycle.indexOf('::Deinitialize()'));
  });

  it('is registered after an edit too, outside the edit\'s undo step', () => {
    const dispatcher = read('Domains/AudioAuthoring/McpAudioAuthoringHandlers.cpp');
    expect(dispatcher).toMatch(/if \(Edited\)\s*\{\s*FMcpOwnTransaction::EndHanded\(\);[\s\S]*?RegisterMetaSoundGraph\(AssetPath\.IsEmpty\(\) \? nullptr : FindObject<UObject>\(nullptr, \*AssetPath\)\);\s*return Edited;/u);
  });
});
