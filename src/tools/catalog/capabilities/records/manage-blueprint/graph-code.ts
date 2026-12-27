/**
 * read_graph_as_code and write_graph_from_code: a Blueprint's graphs as the S-expression text of Epic's UE 5.8
 * Blueprint DSL, and that text written back as nodes (plugin Domains/BlueprintGraph/Code). Own records: folded into a
 * family, their action names' words would join the family primary's aliases.
 */
import { CODE_MAX_LENGTH } from '../../constants.js';
import type { CapabilityRecordSource } from '../../model.js';
import { RUN_TIME_USAGE_OUT, buildRecord } from './helpers.js';
import { P } from './properties.js';
import { REFLECTION_BOUNDARY as ROW } from '../shared/schema-props.js';

export const GRAPH_CODE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    action: 'read_graph_as_code',
    family: 'code',
    topics: ['blueprint as code', 'read blueprint logic as text', 'decompile blueprint', 'blueprint to text', 'what does this blueprint do'],
    summary: 'Read a Blueprint\'s event graphs and functions as text, in the S-expression grammar of Epic\'s UE 5.8 Blueprint DSL (read_graph_dsl / write_graph_dsl), on every UE 5.x: one (event Name (Params) ...) or (fn Name (Params) ...) per event or function; a statement per node that runs, (Category|Title args...) named by the node\'s action-menu id (Development|PrintString, Variables|Default|SetHealth), with trailing arguments still at their defaults left out (a call on the Blueprint itself leaves its unwired Target out; a Target that is wired comes first, every argument after it kept); (bind var (Call ...)) where an output is read later (by output position, _ for one not read); (if cond ... (elif cond ...) (else ...)), (for i (range n) ...), (for elem array ...), (while cond ...), (break), (switch Type value (:Case ...)), (return ...); pure nodes inline: (+ a b), (== a b), (and a b), (not x), (select cond a b), (.x vector), (.yaw rotator), (.location transform), self, literals ("text", 5, true); a node with named exec outputs takes (:Pin ...) continuations (pin names with spaces quoted). Every statement ends with a ; comment naming its node by id: n and the first hex digits of the node\'s GUID (6, more where two nodes read together share them), so ids do not change between reads; nodes gives each id its nodeId (the full GUID other graph actions take) and type, links every wire as "id.Pin -> id.Pin" (codeOnly leaves both out). Where a path runs on into a node already printed, (goto id) says so (Epic\'s own reader leaves that path out); a pure value two statements read is bound once, tagged "pure, runs at each read" (Blueprint works it out again at each read). Reads only: nothing is created, compiled or changed. The first read after the editor starts takes several seconds while the editor builds its node menu.',
    whenToUse: [
      'What a Blueprint does must be read or reviewed in one call, instead of node by node.',
      'Before editing a graph: the code shows what runs and in what order, and the node ids to edit.',
      'A Blueprint\'s logic should be explained, compared with another, or checked against what it is meant to do.',
    ],
    whenNotToUse: [
      'One node\'s pins, defaults or position are needed: get_node_details.',
      'Mistakes that show only in Play should be found: lint_blueprint.',
    ],
    inputProps: {
      blueprintPath: P.blueprintPath,
      graphName: { type: 'string', description: 'One graph: EventGraph, a function\'s name, or a macro or collapsed graph by name (GRAPH_NOT_FOUND lists the graphs); an event\'s name reads that event alone, as entry does. Default: every event graph and function.' },
      entry: { type: 'string', description: 'Only this event or function, by the name its (event or (fn form gives (EventBeginPlay, a custom event such as QuitToTitle, a function): code, nodes and links hold only it, so one event of a 500-node graph is read without the rest. ENTRY_NOT_FOUND lists the entries there are.' },
      words: { type: 'array', minItems: 1, maxItems: 20, items: { type: 'string' }, description: 'In place of the code only its lines that hold one of these, in any case (lines): where a variable, a function or a text is used in the whole Blueprint, or in graphName or entry. The text of a line is what an edit of write_graph_from_code can find.' },
      codeOnly: { type: 'boolean', description: 'Only the code (default false): nodes and links are left out, nodeCount and linkCount stay. For a big graph whose node and link lists dwarf the text when the node GUIDs are not needed.' },
    },
    required: ['blueprintPath'],
    outputProps: {
      code: { type: 'string', description: 'The text (without words): each graph after a "; graph Name" comment line, its events and functions top to bottom (with entry, only that one). An operator node with added inputs prints them all: (and a b c). A call as a value is its first output; another one stands with its pin\'s name before the call: (.impactnormal (Collision|BreakHitResult hit)).' },
      lines: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'With words, in place of code: the lines that hold one of them, at most 200, each with its graph, the entry (event or function) it stands in, and its text.' },
      lineCount: { type: 'number', description: 'With words: how many lines hold one of them.' },
      graphs: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'One row per graph read (with entry, only the graph holding it): name, kind (event_graph, function, macro or graph), nodes, and notInCode (the ids of nodes no event or function reaches, so the code leaves them out; reroutes are never printed; not given with entry).' },
      nodes: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'Every node: id (as the code names it), nodeId (its GUID) and type (its action-menu id). At most 500; not given with codeOnly.' },
      links: { type: 'array', items: { type: 'string' }, description: 'Every wire as "id.OutPin -> id.InPin". At most 1000; not given with codeOnly.' },
      nodeCount: { type: 'number', description: 'Nodes in the graphs read, listed or not (with entry, the nodes it runs and the values those read).' },
      linkCount: { type: 'number', description: 'Wires out of those nodes, listed or not.' },
      truncated: { type: 'boolean', description: 'Present and true when nodes, links or lines stopped at their limit.' },
    },
    effect: 'read',
    latency: 'interactive',
    exampleInput: { action: 'read_graph_as_code', blueprintPath: '/Game/Blueprints/BP_Door', graphName: 'EventGraph' },
    exampleOutput: {
      success: true,
      message: 'BP_Door as code: 1 graph(s), 2 node(s).',
      code: '; graph EventGraph\n(event EventBeginPlay  ; n8c1d0e\n  (Development|PrintString "Door ready"))  ; n1f2e3d\n',
      graphs: [{ name: 'EventGraph', kind: 'event_graph', nodes: 2 }],
      nodes: [{ id: 'n8c1d0e', nodeId: '8C1D0E6A4F2B4C1D9E0F1A2B3C4D5E6F', type: 'AddEvent|EventBeginPlay' }, { id: 'n1f2e3d', nodeId: '1F2E3D4C5B6A49788796A5B4C3D2E1F0', type: 'Development|PrintString' }],
      links: ['n8c1d0e.then -> n1f2e3d.execute'],
      nodeCount: 2,
      linkCount: 1,
    },
  }),
  buildRecord({
    action: 'write_graph_from_code',
    family: 'code',
    topics: ['write blueprint as code', 'blueprint from text', 'rewrite event body', 'rewrite function body', 'code into blueprint nodes', 'add a node to an existing event', 'insert a node into an event', 'an ability task that waits'],
    summary: 'Write a Blueprint\'s logic from text, on every UE 5.x: each (event Name ...) or (fn Name (Params) ...) form replaces that event\'s or function\'s body with nodes made from its statements, in the grammar read_graph_as_code prints (Epic\'s UE 5.8 Blueprint DSL, written out whole in this summary: no file elsewhere describes it), so the way to edit is read, change the text, write it back. A statement is (Category|Title args... :Pin value (:ExecPin stmts...)), the node named by its action-menu id as read_graph_as_code prints it (positional arguments fill the data inputs in order, :Pin names one, a (:Pin ...) continuation runs from that exec output and sees the node\'s outputs as _pin_name; a call that may run on the Blueprint itself leaves its Target, the self input, unwired unless it has an argument for every input, the Target\'s first, or names :self); (bind name (Call ...)) or (bind (first _ third) (Call ...)) names outputs for later statements (a name is bound once); (if cond ... (elif cond ...) (else ...)), (for i (range n) ...), (for i (range a b) ...), (for item array ...), (while cond ...), (break), (switch int|string|name value (:Case ...) (:Default ...)), (return values...), (goto id [Pin]) on to the node with that id (a statement of this code by its ; comment, or a node the write leaves in the graph, so one event can be rewritten alone). Values: names, literals ("text", 5, 1.5, true), (+ - * / % == != < <= > >= and or xor a b), (not x), (- x), (select cond a b), (.x .y .z .pitch .yaw .roll .location .rotation .scale value), self, and an event id alone, (AddEvent|Custom|OnDone), for an event input: that event of the graph bound to the delegate (a Bind Event to ... node), made when no event has that id; % is the integer modulo, the float one when an operand is a float, and == and != on text compare the strings exactly (Equal Exactly). A call used as a value takes the menu entry that gives one (IsValid as a condition is the pure function, not the macro of the same id), and one that gives none is refused there; an id whose title differs from the menu\'s only in spaces, underscores or case is taken as the one entry of its category with that title; an asset or class path on an object or class pin that loads nothing is refused (CODE_INVALID) rather than written as None. An entry\'s inputs are names by their pin names, as read_graph_as_code lists them (an (fn) head must list only names the function has; an (event) head\'s list is optional): code names inputs, add_function or add_event makes them. An event the graph lacks is made (a custom event as Custom|Name), and a function whose head types its inputs, (fn Crack (To:Float Who:Actor) ...), when it returns nothing (else FUNCTION_NOT_FOUND). A form with no statements leaves that body as it is. What a write may remove: the nodes only that event or function reached (its flow and the values that flow read); a node another event also runs stays, and events and functions the code does not name are not touched; a function keeps its return nodes when the new body makes none. A statement whose ; comment names a node of the old body by its id (as read_graph_as_code tags every statement) keeps that node when it is of the same kind (its GUID, position and comment stay; its links and inputs are set afresh), so read, edit, write changes only what was edited; new nodes then go beside the nodes they are wired to. A write that keeps every statement node of the bodies it rewrites (adding statements, rewiring, changing arguments; the value nodes of inline expressions and a function\'s return node are made again from the code) needs only write scope. One that would remove a statement node (code without such ids makes every node new, laid out in columns from its event, a new event below the graph) needs replace true, which needs destructive scope and an explicit consent grant; without it the write is refused before anything changes (REMOVES_NODES) with the nodes it would remove listed under wouldRemove, so sending the code without replace first shows what a rewrite drops. All or nothing: a parse error, an unknown node id (the reply lists the ids the menu offers for that title, or else those starting with it), an undefined name, too many arguments, a pin the node lacks, or code that leaves a Blueprint that compiled not compiling is refused with its line and nothing changes (CODE_PARSE_ERROR, CODE_INVALID, CODE_BREAKS_COMPILE with compileMessages). The reply reads back only the events and functions the code wrote, as read_graph_as_code reads one by entry: their code with the new nodes\' ids, and the nodes and links they run; the rest of their graphs is left out. Refused during Play In Editor (PIE_ACTIVE). The first call after the editor starts takes several seconds while the editor builds its node menu.',
    whenToUse: [
      'An event\'s or function\'s logic should be written or rewritten in one call instead of node by node.',
      'A graph read with read_graph_as_code should be changed: edit the text and write it back.',
      'Logic should work in the game: write it, then send the reply\'s checkInPlay.nextCall (control_editor.run_play_tests) to see it run.',
      'A node should go into an existing event without touching what is there (an effect spawned where a projectile hits, before its damage): read the event, add the statement, write it back with every other statement\'s id; nothing is removed, so write scope is enough.',
    ],
    whenNotToUse: [
      'One node, link or pin default should change and the rest stay exactly as it is (node GUIDs included): create_node, connect_pins, set_pin_default_value.',
      'Variables, event inputs or a function that returns a value must be added: add_variable, add_event, add_function.',
    ],
    inputProps: {
      blueprintPath: P.blueprintPath,
      code: { type: 'string', maxLength: CODE_MAX_LENGTH, description: 'One or more (event Name [(Params)] stmts...) and (fn Name (Params) stmts...) forms, as read_graph_as_code prints them (EventBeginPlay, Custom|Open, a component\'s or widget\'s event as OnComponentBeginOverlap(Zone) or OnClicked(PlayButton)); ; comments are ignored except the node ids gotos name. A function the Blueprint lacks is made from its head, each input as Name:Type with a type as add_function takes it. An event a parent Blueprint has too runs in its place: (|Parent:Tick DeltaSeconds) in it runs the parent\'s as well. Bind only a name a later statement reads: a value nothing reads is refused. (and a b c), or and + - * / alike, takes as many operands as the node has inputs. (.impactnormal (Collision|BreakHitResult hit)) is an output of a call other than its first, by its pin\'s name. What follows a (switch), or an (if) that ends in one, runs after every case, the ones not written too; after a node with other (:Pin ...) cases it goes inside them. What follows an (if) runs after each of its sides that did not end: (return) ends a path, (continue) one pass of a loop. To change a few lines of a long one, send edits instead.' },
      edits: { type: 'array', minItems: 1, maxItems: 32, items: { type: 'object', additionalProperties: false, properties: { find: { type: 'string', maxLength: CODE_MAX_LENGTH, description: 'Text as read_graph_as_code prints it, spaces and ; comments included.' }, replaceWith: { type: 'string', maxLength: CODE_MAX_LENGTH, description: 'What stands there afterwards; empty takes it out.' } }, required: ['find', 'replaceWith'] }, description: 'In place of code, to change a few lines of a long event or function without sending the rest: [{ "find": "\\"Door ready\\"", "replaceWith": "\\"Door open\\"" }]. Each find must stand exactly once in the events and functions there are and is replaced, one after the other; only those touched are written, their other statements kept by the ids in their comments, and one that only gets other values on its line keeps its own (taking a statement out still needs replace). EDIT_NOT_FOUND shows what really stands where the first line of the find was found, EDIT_AMBIGUOUS how often and where it stands; a line number in another refusal counts from the top of what was touched, as edited. Needs the read scope as well as write.' },
      entry: { type: 'string', description: 'With edits: look in this event or function alone, by the name read_graph_as_code\'s entry takes, for a text that stands in several. ENTRY_NOT_FOUND lists those there are.' },
      graphName: { type: 'string', description: 'The event graph (event) forms go into (default: the first). An (fn) form always goes into its own function. With edits: the one graph to look in, a function\'s name too, or an event\'s, which is looked in alone (default: the first event graph and every function).' },
      codeOnly: { type: 'boolean', description: 'Only the code in the reply (default true): nodes and links are left out, nodeCount and linkCount stay, as read_graph_as_code codeOnly does. The code carries every node id a later write or goto needs; false lists the nodes (with their GUIDs) and links too.' },
      replace: { type: 'boolean', description: 'true lets the write remove statement nodes of the bodies it rewrites that the code does not keep by id (needs destructive scope and an explicit consent grant; false or left out needs neither). Without it a write that would remove any is refused with REMOVES_NODES, nothing changed, and wouldRemove lists them (id, nodeId, title, and graph: the event graph or function the node is in).' },
    },
    required: ['blueprintPath'],
    requiredOneOf: ['code', 'edits'],
    outputProps: {
      code: { type: 'string', description: 'The events and functions the code wrote, read back as read_graph_as_code prints them (each after its graph\'s comment line) with the new nodes\' ids; the rest of their graphs is left out.' },
      nodes: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'With codeOnly false: the nodes those events and functions run and the values those read: id (as the code names it), nodeId (its GUID) and type (its action-menu id). At most 500.' },
      links: { type: 'array', items: { type: 'string' }, description: 'With codeOnly false: the wires out of those nodes as "id.OutPin -> id.InPin". At most 1000.' },
      nodeCount: { type: 'number', description: 'Those nodes, listed or not.' },
      linkCount: { type: 'number', description: 'Wires out of those nodes, listed or not.' },
      truncated: { type: 'boolean', description: 'Present and true when nodes or links stopped at their limit.' },
      forms: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'One row per form: form ("event Name" or "fn Name"), graph, nodes (made for it), entryMade (true when its event or function was made) and takenAs, when the menu tells an id of the code another way and only one node can be meant ("Math|Interpolation|Lerp is Math|Float|Lerp", "Class|SpringArmComponent|SetbEnableCameraLag is Class|SpringArmComponent|SetEnableCameraLag"): that node was made.' },
      created: { type: 'number', description: 'Nodes made, new events included.' },
      kept: { type: 'number', description: 'Old-body nodes kept by the ids in the code\'s ; comments.' },
      removed: { type: 'number', description: 'Nodes of the old bodies removed: statement nodes only with replace; the value and return nodes the code makes again are counted here too.' },
      compileMessages: { type: 'array', items: { type: 'string' }, description: 'Compiler messages on the nodes made, as "line N error: ..." or "line N warning: ...", N the line of the statement that made the node.' },
      compiled: { type: 'boolean', description: 'True when the Blueprint compiles after the write (warnings allowed).' },
      compilerStatus: { type: 'string', description: 'Blueprint status after the compile.' },
      diagnostics: { type: 'array', items: ROW, 'x-unreal-reflection-boundary': true, description: 'Compile messages: { severity, message }.' },
      diagnosticsOmitted: { type: 'integer', description: 'Compiler messages and graph-check findings past the first ones listed under diagnostics.' },
      saved: { type: 'boolean', description: 'Whether the Blueprint was saved.' },
      ...RUN_TIME_USAGE_OUT,
      checkInPlay: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'When it compiles and an event prints a literal: why and nextCall, a control_editor.run_play_tests call ready to send that plays the open level and judges each printed text (logged "..." >= 1), so the events are seen to run, not only to compile. With no instance of an actor Blueprint in the level, the call also spawns one into the Play world only (spawn), so it needs no level edit and changes nothing on disk.' },
    },
    outputRequired: ['code'],
    // Keeping every node is an edit as create_node and connect_pins make one; removing nodes is what a delete does, so a
    // call that sends replace needs the destructive scope and its consent, and one without it may remove nothing.
    effect: 'write',
    policyOverride: { raisedBy: { replace: 'destructive' }, consentRaisedBy: { replace: 'explicit' } },
    behavior: { safeToRetry: false },
    latency: 'interactive',
    resources: 'medium',
    exampleInput: { action: 'write_graph_from_code', blueprintPath: '/Game/Blueprints/BP_Door', code: '(event EventBeginPlay\n  (Development|PrintString "Door ready"))' },
    exampleOutput: {
      success: true,
      message: 'Wrote 1 form(s) into BP_Door: 1 node(s) made, 0 kept, 1 removed.',
      code: '; graph EventGraph\n(event EventBeginPlay  ; n8c1d0e\n  (Development|PrintString "Door ready"))  ; n5a6b7c\n',
      nodeCount: 2,
      linkCount: 1,
      forms: [{ form: 'event EventBeginPlay', graph: 'EventGraph', nodes: 1, entryMade: false }],
      created: 1,
      kept: 0,
      removed: 1,
      compiled: true,
      compilerStatus: 'UpToDate',
      saved: true,
    },
  }),
];
