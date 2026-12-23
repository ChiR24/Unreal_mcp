// Edits of a Blueprint that left no undo step, or one for each of their parts. Setting a variable's flags, type,
// metadata or default, adding or removing an event, removing a function, an interface, a timeline and a new parent class
// left none: undo took back the call before them, and with it everything done to the Blueprint since. A graph batch left
// one per operation and a recipe one per node and link (94 for a health behaviour), so one undo took back the last link
// of many. A code write left none. Each is handed one step now, up to each compile it needs part way.

import { readdirSync, readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const source = 'plugins/EngineWire/Source/EngineWire/Private';
const read = (file: string): string => readFileSync(`${source}/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the undo step of a Blueprint edit', () => {
  const dispatcher = read('Domains/Blueprint/McpBPHandlers.cpp');

  it('is handed over by the dispatcher, before any handler runs, for the edits that record none themselves', () => {
    const edits = dispatcher.slice(dispatcher.indexOf('static const TCHAR *const Edits[] = {'), dispatcher.indexOf('for (const TCHAR *Edit : Edits)'));
    for (const edit of ['set_variable_flags', 'set_variable_type', 'set_default', 'set_blueprint_parent_class',
      'implement_interface', 'add_event', 'remove_event', 'remove_function', 'edit_timeline']) {
      expect(edits, edit).toContain(`TEXT("${edit}")`);
    }
    // These record one under the editor's own title; nested in a handed one, that title would be lost.
    for (const edit of ['add_variable', 'remove_variable', 'rename_variable', 'add_function', 'add_component', 'set_variable_metadata']) {
      expect(edits, edit).not.toContain(`TEXT("${edit}")`);
    }
    expect(read('Domains/Blueprint/Variables/McpBPVariableMetadata.cpp')).toContain('FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Set Variable Metadata"))');
    const hand = dispatcher.search(/const FMcpBlueprintHandOver Step\(SubjectOfHandedStep\(Context\), Context\.CleanAction,\s*ActionMatchesPattern\(Context, TEXT\("set_default"\)\) \? &McpRecordClassDefaults : nullptr\);/u);
    expect(hand).toBeGreaterThan(-1);
    expect(hand).toBeLessThan(dispatcher.indexOf('for (FBlueprintRoute Route : Routes)'));
  });

  it('records the Blueprint and each graph\'s own list of nodes, and marks nothing dirty', () => {
    const history = read('Foundation/Blueprint/McpBlueprintUndoHistory.cpp');
    const record = history.slice(history.indexOf('void McpRecordBlueprintEdit('), history.indexOf('void McpRecordClassDefaults('));
    expect(record).toMatch(/Blueprint->Modify\(false\);\s*TArray<UEdGraph\*> Graphs;\s*Blueprint->GetAllGraphs\(Graphs\);\s*for \(UEdGraph\* Graph : Graphs\)\s*\{\s*Graph->Modify\(false\);/u);
    expect(record).not.toMatch(/->Modify\(\);/u);
    // A node made without the flag is recorded by none of its own Modify() calls.
    expect(record).toMatch(/for \(UEdGraphNode\* Node : Graph->Nodes\)[\s\S]*?Node->SetFlags\(RF_Transactional\);/u);
  });

  // The settings of a node, the keys of a timeline and a skeleton's slot groups are in objects the hand-over does not
  // record: undo named the call as taken back and left those as it had set them.
  it('reaches what an edit writes into an object of its own', () => {
    expect(read('Domains/AnimationAuthoring/Blueprints/McpAnimBPTransitionRules.cpp')).toMatch(/if \(bOutChanged\) \{ TransNode->Modify\(\); \}[\s\S]*?TransNode->CrossfadeDuration = /u);
    expect(read('Domains/AnimationAuthoring/Blueprints/McpAnimBPSlotLayers.cpp')).toMatch(/Skeleton->SetFlags\(RF_Transactional\);[^\n]*\n\s*Skeleton->Modify\(\);/u);
    expect(read('Domains/Blueprint/Timeline/McpBPTimelineTracks.cpp')).toMatch(/Curve->SetFlags\(RF_Transactional\);[^\n]*\n\s*Curve->Modify\(\);/u);
  });

  it('is one for a whole batch, a code write or a recipe', () => {
    const graph = read('Domains/BlueprintGraph/McpBPGraphHandlers.cpp');
    const hand = graph.indexOf('const FMcpBlueprintHandOver Step(bWhole ? Context.Blueprint : nullptr, Context.SubAction);');
    expect(hand).toBeGreaterThan(-1);
    expect(hand).toBeLessThan(graph.indexOf('McpGraphCode::HandleReadGraphAsCode'));
    expect(hand).toBeLessThan(graph.indexOf('McpBlueprintGraphHandlers::HandleGraphBatchAction(Context)'));
    expect(graph).toMatch(/const bool bWhole = \(Context\.SubAction == TEXT\("build_graph"\) && !GetJsonBoolField\(Payload, TEXT\("dryRun"\), false\)\) \|\|\s*Context\.SubAction == TEXT\("write_graph_from_code"\);/u);
    // Every recipe action of every module runs through Author.
    const author = read('Domains/BlueprintGraph/Behaviour/McpBPBehaviour.cpp');
    const body = author.slice(author.indexOf('FAuthorResult Author('));
    const step = body.indexOf('const FMcpBlueprintHandOver Step(Blueprint, TEXT("behaviour"));');
    expect(step).toBeGreaterThan(-1);
    expect(step).toBeLessThan(body.indexOf('TakeSnapshot(Blueprint)'));
    expect(step).toBeLessThan(body.indexOf('ApplyPlan('));
  });

  it('holds nothing the node menu makes for the engine itself', () => {
    // The first question of a session makes the engine's template Blueprint (PROTO_BP). In the step of a code write, a refused
    // one taking itself back marked it as garbage, and the editor died a little later.
    const code = 'Domains/BlueprintGraph/Code';
    const asking = readdirSync(`${source}/${code}`).filter((file) => file.endsWith('.cpp') && /GetUiSpec\(|PrimeDefaultUiSpec\(|IsFiltered\(/u.test(read(`${code}/${file}`)));
    expect(asking.sort()).toEqual(['McpGraphCodeCatalog.cpp', 'McpGraphCodeMenuTitle.cpp']);
    expect(read(`${code}/McpGraphCode.h`)).toMatch(/struct FMenuRead\s*\{\s*TGuardValue<ITransaction\*> NotRecorded\{GUndo, nullptr\};\s*\};/u);
    const bodies = asking.flatMap((file) => read(`${code}/${file}`).split(/\n\}\n/u)).filter((body) => /->GetUiSpec\(|->PrimeDefaultUiSpec\(/u.test(body));
    expect(bodies).toHaveLength(3);
    for (const body of bodies) {
      expect(body.indexOf('const FMenuRead Reading;'), body.slice(0, 200)).toBeGreaterThan(-1);
      expect(body.indexOf('const FMenuRead Reading;')).toBeLessThan(body.search(/GetAllActions\(\)|IsFiltered\(/u));
    }
  });

  it('is taken back first when a batch, a code write or a recipe fails', () => {
    const snapshot = read('Domains/BlueprintGraph/Behaviour/McpBPBehaviourSnapshot.cpp');
    const restore = snapshot.slice(snapshot.indexOf('int32 Restore('));
    // The hand-over ends with it: what the snapshot restore does after it was a step whose undo brought the refused nodes back.
    const takeBack = restore.indexOf('FMcpOwnTransaction::TakeBackHanded(false);');
    expect(takeBack).toBeGreaterThan(-1);
    expect(takeBack).toBeLessThan(restore.indexOf('SnapshotMemberGraphs(Blueprint)'));
    expect(read('Foundation/McpOwnTransaction.h')).toMatch(/if \(bGoOn\)\s*\{\s*OpenHanded\(\);\s*\}\s*else\s*\{\s*State\.Record = nullptr;/u);
    // What a snapshot cannot rebuild, the nodes a replace removed, is counted after the restore, not assumed.
    expect(restore).toContain('return Before.NodeGuids.Num() - Live.Num();');
    const author = read('Domains/BlueprintGraph/Behaviour/McpBPBehaviour.cpp');
    expect(author).toContain('const int32 PreviousRemoved = bRestored ? Detail::Restore(Blueprint, Snapshot, Report) : 0;');
  });

  it('is none inside another\'s open transaction, or while one is handed', () => {
    const own = read('Foundation/McpOwnTransaction.h');
    const scope = own.slice(own.indexOf('struct FHandOver'), own.indexOf('struct FPause'));
    expect(scope).toContain('bHanded(InRecord && !IsHanded() && GEditor && !GEditor->IsTransactionActive())');
    expect(scope).toMatch(/~FHandOver\(\)\s*\{\s*if \(bHanded\)\s*\{\s*EndHanded\(\);/u);
  });
});

// Undo finds a default object by name, so the one a compile makes in its place takes the values back; what kept a write to
// one out of the history was the transactional flag it lacks, which Modify needs to record anything.
describe('the undo step of a write to a Blueprint\'s class defaults', () => {
  it('records the default object, the components in it and the Blueprint, each flagged first', () => {
    const history = read('Foundation/Blueprint/McpBlueprintUndoHistory.cpp');
    const record = history.slice(history.indexOf('void McpRecordClassDefaults('), history.indexOf('FMcpBlueprintHandOver::FMcpBlueprintHandOver('));
    expect(record).toMatch(/Blueprint->Modify\(false\);[\s\S]*?Defaults->GetDefaultSubobjects\(Objects\);\s*Objects\.Add\(Defaults\);/u);
    expect(record).toMatch(/Object->SetFlags\(RF_Transactional\);\s*Object->Modify\(false\);/u);
  });

  it('is left by the property setter too, with the text of a declared variable\'s default and the defaults that follow', () => {
    const setter = read('Domains/Property/McpPropObjectSet.cpp');
    expect(setter).toMatch(/if \(bIsClassDefaultObject && ResolvedBlueprint\) RootObject->SetFlags\(RF_Transactional\);\s*RootObject->Modify\(bMarkDirty\);/u);
    expect(read('Domains/Property/McpPropTarget.cpp')).toMatch(/Blueprint->Modify\(false\);[^\n]*\n\s*Blueprint->NewVariables\[Index\]\.DefaultValue = Text;/u);
    expect(read('Domains/Property/McpPropCdoPropagation.cpp')).toMatch(/Instance->SetFlags\(RF_Transactional\);[^\n]*\n\s*Instance->Modify\(\);/u);
  });

  it('is handed over for each networking route that writes them, and none for a route that only reads', () => {
    const networking = read('Domains/Networking/McpNetHandlers.cpp');
    const routes = [...networking.matchAll(/\{TEXT\("([a-z_]+)"\), \w+, EEdits::(\w+)\}/gu)].map((found) => [found[1], found[2]] as const);
    expect(routes.length).toBe(28);
    for (const [name, edits] of routes) {
      const reads = /^(?:get_|check_|audit_|test_)/u.test(name) || name === 'set_owner' || name === 'configure_net_driver';
      expect(edits === 'Nothing', name).toBe(reads);
    }
    for (const name of ['set_net_dormancy', 'set_always_relevant', 'configure_client_prediction', 'set_net_role']) {
      expect(routes.find((route) => route[0] === name)?.[1], name).toBe('ClassDefaults');
    }
    expect(networking.indexOf('const FMcpBlueprintHandOver Step(')).toBeLessThan(networking.indexOf('return Route.Handler(Context);'));
  });

  it('is handed over for an edit of a game mode, an AI\'s movement and its team', () => {
    const framework = read('Domains/GameFramework/McpGameFrameworkHandlers.cpp');
    expect(framework.indexOf('const FMcpBlueprintHandOver Step(bEdits ?')).toBeGreaterThan(-1);
    expect(framework.indexOf('const FMcpBlueprintHandOver Step(bEdits ?')).toBeLessThan(framework.indexOf('HandleCoreClassAction(Context)'));
    expect(read('Domains/AI/Navigation/McpAIMovement.cpp')).toMatch(/const FMcpBlueprintHandOver Step\(Blueprint, TEXT\("set_ai_movement"\), &McpRecordClassDefaults\);\s*MovementComp->Modify\(\);/u);
    const team = read('Domains/AI/Perception/McpAIPerceptionTeam.cpp');
    expect(team.indexOf('const FMcpBlueprintHandOver Step(Blueprint, TEXT("set_perception_team"), &McpRecordClassDefaults);')).toBeLessThan(team.indexOf('AddMemberVariable(Blueprint, TeamVarName'));
  });
});

describe('the undo step of the other Blueprint edits', () => {
  it('is handed over for an Animation Blueprint\'s graphs by the animation dispatcher', () => {
    const animation = read('Domains/AnimationAuthoring/McpAnimAuthoringHandlers.cpp');
    const edits = animation.slice(animation.indexOf('static const TSet<FString> GraphEdits = {'), animation.indexOf('const FMcpBlueprintHandOver Step('));
    for (const edit of ['add_state_machine', 'add_state', 'add_transition', 'delete_transition', 'set_transition_rules', 'add_blend_node',
      'add_cached_pose', 'add_slot_node', 'add_layered_blend_per_bone', 'set_anim_graph_node_value']) {
      expect(edits, edit).toContain(`TEXT("${edit}")`);
    }
    expect(animation.indexOf('const FMcpBlueprintHandOver Step(')).toBeLessThan(animation.indexOf('for (const FAuthoringHandler Handler : Handlers)'));
  });

  it('records the components for an ability component and a spline mesh component', () => {
    const abilities = read('Domains/GAS/McpGASComponents.cpp');
    expect(abilities.match(/const FMcpBlueprintHandOver Step\(Blueprint, SubAction, &McpRecordComponents\);/gu)).toHaveLength(2);
    expect(read('Domains/GAS/McpGASAttributes.cpp')).toContain('const FMcpBlueprintHandOver Step(Blueprint, SubAction);');
    expect(read('Domains/Spline/McpSplineMeshBP.cpp')).toMatch(/const FMcpBlueprintHandOver Step\(Blueprint, TEXT\("add spline mesh component"\), &McpRecordComponents\);\s*USCS_Node\* NewNode = SCS->CreateNode\(/u);
    const history = read('Foundation/Blueprint/McpBlueprintUndoHistory.cpp');
    const record = history.slice(history.indexOf('void McpRecordComponents('));
    // Each template with the objects it owns: a perception component keeps every sense's settings in one.
    expect(record).toMatch(/FMcpOwnTransaction::RecordAsset\(Scs\);[\s\S]*?FMcpOwnTransaction::RecordAsset\(Template\);/u);
  });

  it('is one for all the level Blueprint nodes a purge removes, closed before the level is saved', () => {
    const removal = read('Domains/LevelStructure/McpLevelStructureBPNodeRemoval.cpp');
    const purge = removal.slice(removal.indexOf('TArray<FString> Removed;'));
    expect(purge).toMatch(/\{\s*(?:\/\/[^\n]*\n\s*)?const FScopedTransaction Transaction\([^;]*;\s*LevelBP->Modify\(\);\s*for \(UEdGraphNode\* Node : ToRemove\)\s*\{[^}]*RemoveNode\(LevelBP, Node, true\);\s*\}\s*\}/u);
    expect(purge.indexOf('FScopedTransaction')).toBeLessThan(purge.indexOf('SendLevelEditResult('));
  });
});
