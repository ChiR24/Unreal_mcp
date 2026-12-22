// Of the edits of a widget tree only arrange_widgets left an undo step: adding, moving, restyling, binding, renaming
// or removing a widget changed the Widget Blueprint outside any transaction, so undo took back the call before it and
// a failed script's rollback left the widget edit in place. The widget dispatcher now hands a step over for every
// other sub-action that edits a tree, the way the designer records one. A handed step is paused across each compile
// and save: a compile inside an open step records the replacement of a Blueprint's placed actors in it.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the undo step of a widget edit', () => {
  const dispatcher = read('Domains/WidgetAuthoring/McpWidgetHandlers.cpp');
  const hand = dispatcher.indexOf('FMcpOwnTransaction::Hand(FText::FromString(TEXT("Widget: ") + SubAction), [Subject, bGraphs]()');

  it('is handed over by the dispatcher before any handler runs, and records the Blueprint, its tree and every widget', () => {
    expect(hand).toBeGreaterThan(-1);
    expect(hand).toBeLessThan(dispatcher.indexOf('for (FWidgetAuthoringActionHandler Handler : Handlers)'));
    const recorded = dispatcher.slice(hand, dispatcher.indexOf('ON_SCOPE_EXIT'));
    expect(recorded).toContain('Blueprint->Modify(false);');
    expect(recorded).toMatch(/Blueprint->WidgetTree->SetFlags\(RF_Transactional\);\s*Blueprint->WidgetTree->Modify\(false\);/u);
    expect(recorded).toMatch(/ForEachWidget\(\[\]\(UWidget\* Widget\)\s*\{\s*Widget->SetFlags\(RF_Transactional\);\s*Widget->Modify\(false\);/u);
    // Nothing is marked dirty by the recording: an edit that is refused leaves the asset clean and no step.
    expect(recorded).not.toMatch(/->Modify\(\);/u);
  });

  it('records the graphs and their nodes for a binding, whose event and call are wired there', () => {
    expect(dispatcher).toContain('const bool bGraphs = SubAction.StartsWith(TEXT("bind_"));');
    const recorded = dispatcher.slice(hand, dispatcher.indexOf('ON_SCOPE_EXIT'));
    expect(recorded).toMatch(/if \(bGraphs\)\s*\{\s*Blueprint->GetAllGraphs\(Graphs\);/u);
    expect(recorded).toMatch(/Graph->Modify\(false\);\s*for \(UEdGraphNode\* Node : Graph->Nodes\)\s*\{\s*if \(Node\)\s*\{\s*Node->Modify\(false\);/u);
  });

  // Not only for an animation edit: a widget's rename rewrites the bindings of the animations that drive it, and the
  // undo of a rename that had not recorded them left those animations bound to a name no widget had.
  it('records every animation with all it holds, whatever the edit: its bindings, scene, tracks and sections', () => {
    const recorded = dispatcher.slice(hand, dispatcher.indexOf('ON_SCOPE_EXIT'));
    expect(recorded).toMatch(/for \(int32 Index = 0; Index < Blueprint->Animations\.Num\(\); \+\+Index\)[\s\S]*?RecordInner\(Animation\);\s*ForEachObjectWithOuter\(Animation, RecordInner\);/u);
    expect(recorded).toMatch(/const auto RecordInner = \[\]\(UObject\* Inner\)\s*\{\s*Inner->SetFlags\(RF_Transactional\);\s*Inner->Modify\(false\);/u);
    // The walk's third argument changed type in UE 5.8: its default includes nested objects in every 5.x.
    expect(recorded).not.toMatch(/ForEachObjectWithOuter\(Animation, RecordInner, /u);
  });

  it('is not handed for a read, a viewmodel edit, a new Blueprint, or inside another open step', () => {
    const rule = dispatcher.slice(dispatcher.indexOf('const bool bTreeEdit ='), hand);
    for (const prefix of ['get_', 'audit_', 'preview_', 'list_', 'compile_']) {
      expect(rule).toContain(`!SubAction.StartsWith(TEXT("${prefix}"))`);
    }
    // create_widget_blueprint makes the asset; create_widget_animation edits one.
    expect(rule).toContain('(!SubAction.StartsWith(TEXT("create_")) || bAnimations)');
    expect(rule).toContain('!SubAction.Contains(TEXT("viewmodel"))');
    // arrange_widgets records a step of its own ("Arrange Widgets"), which its reply names.
    expect(rule).toContain('SubAction != TEXT("arrange_widgets")');
    expect(read('Domains/WidgetAuthoring/Arrange/McpWidgetArrange.cpp')).toContain('FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Arrange Widgets"))');
    expect(rule).toContain('!FMcpOwnTransaction::IsHanded() && !GEditor->IsTransactionActive()');
  });

  it('ends when the dispatcher returns', () => {
    expect(dispatcher.slice(dispatcher.indexOf('ON_SCOPE_EXIT'))).toMatch(/if \(bHanded\)\s*\{\s*FMcpOwnTransaction::EndHanded\(\);/u);
  });
});

describe('a handed step', () => {
  const own = read('Foundation/McpOwnTransaction.h');

  it('is paused across a Blueprint compile and an asset save by the wrappers that run them', () => {
    const compile = read('Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h');
    const compileBody = compile.slice(compile.indexOf('static inline void McpCompileBlueprint('));
    expect(compileBody.indexOf('const FMcpOwnTransaction::FPause StepPause;')).toBeGreaterThan(-1);
    expect(compileBody.indexOf('const FMcpOwnTransaction::FPause StepPause;')).toBeLessThan(compileBody.indexOf('FKismetEditorUtilities::CompileBlueprint('));
    const save = read('Safety/McpSafeOperationsAssetSave.h');
    const saveBody = save.slice(save.indexOf('inline bool McpSafeAssetSave(UObject* Asset)'));
    expect(saveBody.indexOf('const FMcpOwnTransaction::FPause StepPause;')).toBeGreaterThan(-1);
    expect(saveBody.indexOf('const FMcpOwnTransaction::FPause StepPause;')).toBeLessThan(saveBody.indexOf('UPackage* Package = Cast<UPackage>(Asset);'));
  });

  it('ends before the work and begins again after it with everything recorded anew', () => {
    const pause = own.slice(own.indexOf('struct FPause'), own.indexOf('private:\n\tstatic const FTransaction* TopStep()'));
    expect(pause).toMatch(/FPause\(\)\s*: bPaused\(Handed\(\)\.Step\.IsValid\(\)\)\s*\{\s*if \(bPaused\)\s*\{\s*CloseHanded\(\);/u);
    expect(pause).toMatch(/~FPause\(\)\s*\{\s*if \(bPaused && Handed\(\)\.Record\)\s*\{\s*OpenHanded\(\);/u);
    // One step at a time: a second one opened inside the first would nest in it and be no step of its own.
    expect(own).toMatch(/static void OpenHanded\(\)\s*\{\s*FHanded& State = Handed\(\);\s*if \(!State\.Step\)[^\n]*\n\s*\{\s*State\.Step = MakeUnique<FMcpOwnTransaction>\(State\.Title\);\s*State\.Record\(\);/u);
  });

  it('notes each step the buffer kept, so a handler whose change failed can take them all back', () => {
    expect(own).toMatch(/if \(Top && Top != Was\)\s*\{\s*State\.Kept\.Add\(Top->GetContext\(\)\.TransactionId\);/u);
    const takeBack = own.slice(own.indexOf('static bool TakeBackHanded()'), own.indexOf('struct FPause'));
    // Only its own steps, newest first, while each is still the newest; none can be redone.
    expect(takeBack).toContain('Top->GetContext().TransactionId == State.Kept.Last()');
    expect(takeBack).toContain('GEditor->Trans->GetUndoCount() == 0');
    expect(takeBack).toContain('GEditor->UndoTransaction(false)');
  });

  it('is one for the editor: the wrappers are inline in every module, so its state is exported from the core one', () => {
    expect(own).toContain('ENGINEWIRE_API static FHanded& Handed();');
    expect(read('Foundation/McpScopedEditorTransaction.cpp')).toMatch(/FMcpOwnTransaction::FHanded& FMcpOwnTransaction::Handed\(\)\s*\{\s*static FHanded State;/u);
  });
});

describe('a widget made by an add', () => {
  const typed = read('Domains/WidgetAuthoring/Support/McpWidgetAddWidget.cpp');
  const generic = read('Domains/WidgetAuthoring/Components/McpWidgetGenericComponent.cpp');
  const entry = read('Domains/WidgetAuthoring/Components/McpWidgetListEntry.cpp');

  // The step records a widget as it is made, and a compile ends the step so far. A step that only made an object is
  // one the editor discards: undoing the add then left the list view alive under the tree, the next compile renamed
  // it TRASH_<name> into the transient package, and a redo brought that copy back into the tree.
  it('is made after what the add needs compiled first: a list view\'s entry Blueprint is prepared before the list exists', () => {
    expect(typed.indexOf('BeforeConstruct();')).toBeGreaterThan(-1);
    expect(typed.indexOf('BeforeConstruct();')).toBeLessThan(typed.indexOf('ConstructWidget<UWidget>(WidgetClass'));
    expect(read('Domains/WidgetAuthoring/Components/McpWidgetTypedComponents.cpp'))
      .toMatch(/McpSetListEntryClass\(Widget, Entry\);\s*\}, \[&\]\(\) \{ McpPrepareListEntryClass\(Entry, ResultJson\); \}\);/u);
    expect(generic.indexOf('McpPrepareListEntryClass(EntryClass, ResultJson);')).toBeGreaterThan(-1);
    expect(generic.indexOf('McpPrepareListEntryClass(EntryClass, ResultJson);')).toBeLessThan(generic.indexOf('ConstructWidget<UWidget>(WidgetClass'));
    // The widget is only given the class afterwards; nothing is compiled between making it and seating it.
    const set = entry.slice(entry.indexOf('void McpSetListEntryClass('));
    expect(set).not.toMatch(/McpSafeCompileBlueprint|McpSafeAssetSave|FPause/u);
  });

  it('leaves the entry Blueprint\'s own change out of the list\'s undo step', () => {
    const prepare = entry.slice(entry.indexOf('void McpPrepareListEntryClass('), entry.indexOf('void McpSetListEntryClass('));
    expect(prepare).toMatch(/const FMcpOwnTransaction::FPause StepPause;\s*EntryBP->Modify\(\);/u);
  });

  // Undo takes an added widget out of the tree, marks it garbage and keeps the object, which still holds its name:
  // a widget of another class made under that name was a Fatal log ("Cannot replace existing object of a different
  // class"), and so is a rename onto any object.
  it('is made under a name that was freed first, wherever widgets are made', () => {
    const files = ['Support/McpWidgetAddWidget.cpp', 'Components/McpWidgetGenericComponent.cpp', 'Templates/McpWidgetSpec.cpp',
      'Support/McpWidgetTreeMutation.h'];
    for (const file of files) {
      const lines = read(`Domains/WidgetAuthoring/${file}`).split('\n');
      const made = lines.flatMap((line, index) => (line.includes('ConstructWidget<') ? [index] : []));
      expect(made.length, file).toBeGreaterThan(0);
      for (const index of made) {
        expect(lines[index - 1], `${file}:${index + 1}`).toContain('McpReleaseWidgetName(');
      }
    }
    expect(read('Domains/WidgetAuthoring/Support/McpWidgetManipulation.cpp'))
      .toMatch(/McpReleaseWidgetName\(WidgetBP->WidgetTree, NewFName\);\s*TargetWidget->Rename\(\*NewName, nullptr, REN_DontCreateRedirectors\);/u);
    // A copy made again after its undo is named as the first was: the name held by the undone copy counted as taken,
    // and the second copy came out as "<name>_1" whatever name was asked for.
    const copy = read('Domains/WidgetAuthoring/Support/McpWidgetDuplicate.cpp');
    expect(copy).toMatch(/FName Name\(\*Wanted\);\s*(?:\/\/[^\n]*\n\s*)*WidgetAuthoringHelpers::McpReleaseWidgetName\(WidgetBP->WidgetTree, Name\);\s*for \(int32 Suffix = 1;/u);
  });

  it('frees only a name held outside the tree, and outside the undo history', () => {
    const registry = read('Domains/WidgetAuthoring/Support/McpWidgetGuidReg.cpp');
    const release = registry.slice(registry.indexOf('void McpReleaseWidgetName('), registry.indexOf('void McpReleaseAnimationName('));
    expect(release).toContain('StaticFindObjectFast(nullptr, WidgetTree, Name)');
    expect(release).toContain('Left != WidgetTree->FindWidget(Name)');
    expect(registry).toContain('Left->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);');
  });

  it('is discarded with the call\'s step when it cannot be seated, so the refused add leaves nothing in the history', () => {
    const tree = read('Domains/WidgetAuthoring/Support/McpWidgetTree.cpp');
    const discard = tree.slice(tree.indexOf('void McpDiscardNewWidget('), tree.indexOf('void ClearWidgetTreeForRebuild('));
    expect(discard).toMatch(/if \(!FMcpOwnTransaction::TakeBackHanded\(\)\)\s*\{\s*UnregisterWidgetGuid\(WidgetBP, Widget\);\s*WidgetBP->WidgetTree->RemoveWidget\(Widget\);/u);
    expect(discard).toContain('Widget->Rename(nullptr, GetTransientPackage()');
    expect(typed.match(/McpDiscardNewWidget\(WidgetBP, Widget\);/gu)).toHaveLength(2);
    expect(generic).toContain('McpDiscardNewWidget(WidgetBP, NewWidget);');
  });

  // A tree built from a spec makes its widgets one by one. A build refused after the first was made removed them by
  // hand inside the open step, which then kept the made widgets as its change: undo took back a build that had added
  // nothing, in place of the edit before it.
  it('is discarded with the call\'s step when a tree build fails part way', () => {
    const spec = read('Domains/WidgetAuthoring/Templates/McpWidgetSpec.cpp');
    const rollback = spec.slice(spec.indexOf('void McpRollbackWidgetSpec('));
    expect(rollback).toMatch(/const bool bTakenBack = FMcpOwnTransaction::TakeBackHanded\(\);/u);
    expect(rollback).toMatch(/if \(!bTakenBack\)\s*\{\s*UnregisterWidgetGuid\(WidgetBP, Widget\);\s*WidgetBP->WidgetTree->RemoveWidget\(Widget\);\s*\}/u);
    // Its name is freed either way.
    expect(rollback).toContain('Widget->Rename(nullptr, GetTransientPackage()');
  });
});

describe('an animation made again after its create was undone', () => {
  it('finds its name free: the one the undo left is moved out before the name is checked', () => {
    const create = read('Domains/WidgetAuthoring/Animation/McpWidgetAnimCore.cpp');
    expect(create.indexOf('McpReleaseAnimationName(WidgetBP, FName(*AnimationName));')).toBeGreaterThan(-1);
    expect(create.indexOf('McpReleaseAnimationName(WidgetBP, FName(*AnimationName));')).toBeLessThan(create.indexOf('FKismetNameValidator Validator(WidgetBP);'));
    const registry = read('Domains/WidgetAuthoring/Support/McpWidgetGuidReg.cpp');
    const release = registry.slice(registry.indexOf('void McpReleaseAnimationName('), registry.indexOf('void RemoveWidgetAnimation('));
    // Only an animation the Blueprint no longer lists: one in use keeps its name and the create is refused.
    expect(release).toContain('!WidgetBP->Animations.Contains(Left)');
  });
});

describe('a binding that does not compile', () => {
  const bindings = read('Domains/WidgetAuthoring/Bindings/McpWidgetPropBindings.cpp');

  it('takes its step back instead of leaving an add and a remove in the history', () => {
    expect(bindings).toMatch(/if \(!FMcpOwnTransaction::TakeBackHanded\(\)\)\s*\{\s*WidgetBP->Bindings\.Remove\(Binding\);/u);
  });

  // Adding the getter's graph marks the Blueprint dirty: read after it, a Blueprint that was already broken looked
  // sound, and the refusal blamed the binding (BINDING_INVALID) for the Blueprint's own error.
  it('knows whether the Blueprint was already broken before its getter is built', () => {
    expect(bindings.indexOf('const bool bWasBroken = WidgetBP->Status == BS_Error;')).toBeGreaterThan(-1);
    expect(bindings.indexOf('const bool bWasBroken = WidgetBP->Status == BS_Error;')).toBeLessThan(bindings.indexOf('Generated = BuildGetter('));
  });
});
