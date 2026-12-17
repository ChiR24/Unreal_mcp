// Setting a property or a transform on a Blueprint's component, moving it under another parent, or editing several in
// one modify_scs batch changed the component templates outside any transaction: the call left no undo step, so undo
// took back the call before it and a failed script's rollback left the edit in place. Each is now a step the way the
// Blueprint editor records one: the template is made transactional and recorded before it changes, the placed copies
// that follow it are recorded through their owner, and the step ends before the compile.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private/Domains';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the undo step of a component edit', () => {
  const header = read('SCS/McpSCSHandlers.h');

  it('is cancelled when its handler returns before the compile, and records a template without dirtying it', () => {
    expect(header).toMatch(/~FMcpScsEditStep\(\) \{\s*if \(Transaction\) \{\s*Transaction->Cancel\(\);/u);
    expect(header).toMatch(/static void Record\(UObject \*Template\) \{\s*if \(bOwnStepOpen && Template\) \{\s*Template->SetFlags\(RF_Transactional\);\s*Template->Modify\(false\);/u);
  });

  it('ends before the compile, once the placed copies that follow the template are in it', () => {
    const finalize = read('SCS/McpSCSHandlers.cpp');
    const body = finalize.slice(finalize.indexOf('void FSCSHandlers::FinalizeTemplateEdit('));
    const push = body.indexOf('Defaults.Propagate(&UpdatedInstances);');
    const close = body.indexOf('Step.Close();');
    const compile = body.indexOf('FinalizeBlueprintSCSChange(Blueprint, bOutCompiled, bOutSaved);');
    expect(push).toBeGreaterThan(-1);
    expect(close).toBeGreaterThan(push);
    expect(compile).toBeGreaterThan(close);
    // A copy written only after the compile is a step of its own.
    expect(body.slice(compile)).toMatch(/FMcpScsEditStep LateStep\(TEXT\("Update Placed Components"\)\);\s*Defaults\.Propagate\(&UpdatedAgain\);\s*LateStep\.Close\(\);/u);
  });

  it('records a placed copy as the Blueprint editor does: a script-made part through its owner', () => {
    const propagate = read('SCS/McpSCSPropagate.h');
    const record = propagate.slice(propagate.indexOf('inline void RecordCopy(UObject *Component)'), propagate.indexOf('struct FDefaults'));
    // Only in a step of the edit's own, which ends before the compile: an actor recorded in a step still open when
    // its Blueprint is compiled (the coplanar fix's) is replaced under its record, and undoing that step took it out
    // of the level.
    expect(record).toContain('UActorComponent *Placed = FMcpScsEditStep::bOwnStepOpen ? Cast<UActorComponent>(Component) : nullptr;');
    expect(record).toMatch(/if \(Placed && !Placed->IsCreatedByConstructionScript\(\)\)\s*Component->SetFlags\(RF_Transactional\);/u);
    expect(record).toContain('Component->Modify();');
    expect(record).toMatch(/if \(AActor \*Owner = Placed \? Placed->GetOwner\(\) : nullptr\)\s*Owner->Modify\(\);/u);
    expect(propagate).toMatch(/if \(Written\.Num\(\) == 0\)\s*RecordCopy\(Component\);/u);
  });
});

describe('each component edit opens that step', () => {
  it('set_scs_property: before the template is found, and the template is recorded before it is written', () => {
    const set = read('SCS/McpSCSSetProp.cpp');
    const open = set.indexOf('FMcpScsEditStep Step(TEXT("Set Component Property"));');
    expect(open).toBeGreaterThan(-1);
    expect(open).toBeLessThan(set.indexOf('McpPropertyCdoComponents::FindCdoComponent('));
    const record = set.indexOf('Step.Record(ComponentTemplate);');
    expect(record).toBeGreaterThan(open);
    expect(record).toBeLessThan(set.indexOf('McpApplyCollisionSetterKey(TemplateComponent, PropertyName, PropertyValue, CollisionError)'));
    expect(record).toBeLessThan(set.indexOf('ApplyJsonValueToProperty(ContainerPtr, TargetProp, PropertyValue,'));
    expect(set).toContain('FinalizeTemplateEdit(Blueprint, Defaults, Step, Result, bCompiled, bSaved);');
  });

  it('set_scs_transform likewise', () => {
    const set = read('SCS/McpSCSSetTransform.cpp');
    const open = set.indexOf('FMcpScsEditStep Step(TEXT("Set Component Transform"));');
    expect(open).toBeGreaterThan(-1);
    expect(open).toBeLessThan(set.indexOf('McpPropertyCdoComponents::FindCdoComponent('));
    expect(set.indexOf('Step.Record(SceneComp);')).toBeLessThan(set.indexOf('SceneComp->SetRelativeLocation('));
    expect(set).toContain('FinalizeTemplateEdit(Blueprint, Defaults, Step, Result, bCompiled, bSaved);');
  });

  it('reparent_scs_component: the step ends before each of its two compiles', () => {
    const move = read('SCS/McpSCSReparent.cpp');
    expect(move).toMatch(/FMcpScsEditStep Step\(TEXT\("Reparent Component"\)\);\s*Blueprint->Modify\(false\);/u);
    expect(move.match(/Step\.Close\(\);\s*FinalizeBlueprintSCSChange\(/gu)).toHaveLength(2);
    expect(move.match(/FinalizeBlueprintSCSChange\(/gu)).toHaveLength(2);
  });

  it('the values a single add sets on the component it added open none: one undo takes the add back', () => {
    const add = read('Blueprint/Components/McpBPScsAddComponent.cpp');
    const guard = add.indexOf('TGuardValue<bool> WithinAdd(FMcpScsEditStep::bWithinAdd, true);');
    expect(guard).toBeGreaterThan(add.indexOf('FSCSHandlers::AddSCSComponent('));
    expect(guard).toBeLessThan(add.indexOf('FSCSHandlers::SetSCSComponentTransform('));
    expect(guard).toBeLessThan(add.indexOf('FSCSHandlers::SetSCSComponentProperty('));
    // Nor does an edit made inside a step another handler has open (the coplanar fix): cancelling a nested step
    // cancels the whole of the one around it.
    expect(read('SCS/McpSCSHandlers.h')).toContain('Transaction(bWithinAdd || GUndo ? nullptr : MakeUnique<FScopedTransaction>(FText::FromString(Title)))');
  });
});

// The engine's relative setters move a component by the difference from its cached world transform, and nothing
// refreshes that cache when the relative values are written under it (an undo restores them directly). Asked for the
// values the cache still held, the setters moved nothing: undo a transform, set the same transform again, and the
// call answered "Transform did not stick".
describe('a template whose transform is set', () => {
  it('has its cached world transform brought up to date before the setters run', () => {
    const single = read('SCS/McpSCSSetTransform.cpp');
    const refresh = single.indexOf('SceneComp->UpdateComponentToWorld();');
    expect(refresh).toBeGreaterThan(single.indexOf('Step.Record(SceneComp);'));
    expect(refresh).toBeLessThan(single.indexOf('SceneComp->SetRelativeLocation('));
    const batch = read('Blueprint/Components/McpBPScsTransform.h');
    expect(batch).toMatch(/Scene->UpdateComponentToWorld\(\);\s*Scene->SetRelativeLocation\(Location\);/u);
  });
});

describe('a modify_scs batch', () => {
  it('is in a step that ends before every compile and begins again after one inside the batch', () => {
    const batch = read('Blueprint/Components/McpBPModifyScs.cpp');
    const begin = batch.indexOf('FMcpScsBatchStep::Begin(LocalBP);');
    expect(begin).toBeGreaterThan(-1);
    expect(begin).toBeLessThan(batch.indexOf('LocalBP->Modify();'));
    expect(batch).toMatch(/FMcpScsBatchStep::End\(\);\s*FinalizeModifyScsResponse\(Context, State, LocalBP\);/u);
    const ops = read('Blueprint/Components/McpBPModifyScsComponentOps.cpp');
    expect(ops).toMatch(/FMcpScsBatchStep::End\(\);\s*McpSafeCompileBlueprint\(LocalBP\);\s*FMcpScsBatchStep::Begin\(LocalBP\);/u);
    // Every step holds the Blueprint, so undoing any of them names it as needing a compile.
    expect(read('SCS/McpSCSHandlers.h')).toMatch(/static void Begin\(UBlueprint \*Blueprint\) \{\s*if \(!GUndo\) \{\s*Open\(\) = MakeUnique<FScopedTransaction>\(FText::FromString\(TEXT\("Edit Components"\)\)\);\s*FMcpScsEditStep::bOwnStepOpen = true;\s*Blueprint->Modify\(false\);/u);
    expect(ops.match(/McpSafeCompileBlueprint\(/gu)).toHaveLength(1);
    // The template an operation edits is recorded before the first value goes on it.
    expect(ops.indexOf('FMcpScsEditStep::Record(Template);')).toBeLessThan(ops.indexOf('McpScsTransform::Apply(Template, Op, Defaults, bAnySuccess)'));
  });

  it('gives the copies written after its last compile a step of their own', () => {
    const finalize = read('Blueprint/Components/McpBPModifyScsFinalize.cpp');
    expect(finalize).toMatch(/FMcpScsEditStep LateStep\(TEXT\("Update Placed Components"\)\);\s*const int32 Repropagated = McpScsPropagate::RepropagatePending\(&RepropagateMissed\);\s*LateStep\.Close\(\);/u);
    expect(finalize.indexOf('McpCompileBlueprintWithDiagnostics(LocalBP, CompileInfo, CompileError, 6)')).toBeLessThan(finalize.indexOf('FMcpScsEditStep LateStep('));
  });
});
