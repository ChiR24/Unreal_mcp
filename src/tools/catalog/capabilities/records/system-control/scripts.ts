/**
 * run_script: many capability calls in one request, with the loops, conditions and values in between that a model
 * would otherwise carry through its own context (plugin Domains/Scripts). Its own family: folded into one, its action
 * name's words would join that family primary's aliases.
 */
import { CODE_MAX_LENGTH } from '../../constants.js';
import type { CapabilityRecordSource } from '../../model.js';
import { ANY_EDITOR_STATE, buildCoreRecord } from '../core/builder.js';

const PT = 'system_control';

export const SCRIPT_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: PT,
    action: 'run_script',
    domain: 'system',
    family: 'script',
    topics: ['run a script of calls', 'loop over actors', 'many calls in one', 'call for each result', 'if then else over results', 'all or nothing changes'],
    summary: 'Run a script of capability calls in one request, on every UE 5.x, in the S-expression grammar of read_graph_as_code: (let name (capability.id :param value ...)) calls a capability and keeps what it returns (what a direct execute returns: its declared output fields, the rest under details), name.field.0.field reads into it; (for item list ...) goes over a list, (range n) counts 0 to n-1, (map item list value) makes a list of one value per item (a loop\'s lets stay inside it, so this is how a list is gathered: (let labels (map a found.actors a.label))); (if cond ... (else ...)) runs statements, and as a value (if cond a b) picks a when cond is true, b when not, evaluating only the one picked: (let z (if (> n 0) 100 0)); (expect "assertion") checks the editor in execute\'s expect language (Crate1.location.z in 0..100, Lamp on Table; the text can be made as it runs: (expect (+ c.label " on Floor"))), or a condition on a value the script holds, such as a call\'s reply: (expect (== r.verdict "pass")); (return value) ends the script with its result. Expressions: (not a), (and a b), (or a b), (== a b), (!= a b), (< a b), (<= a b), (> a b), (>= a b), (+ a b) (it also joins text: (+ "Crate_" i), a whole number without a point and any other with at most six decimals), (- a b), (* a b), (/ a b), (list a b), (obj :x 1 :y 2), literals, null and names; a name is bound once in its block. The whole script is checked before anything runs: every call names a capability, with only parameters its contract declares and each one it requires, and every name is bound before use. Each call is then held to everything a direct execute is (its contract, the caller\'s scope and path limits, the console policy) and runs on its handler inside this one request; a call that answers later is waited for within deadlineMs, so a later call can use what it made. Each capability the script calls that asks for consent must be named in destructive: the run then asks for one elevated consent, which covers those; a script that names none needs no consent. An uncaught failure stops the script and rolls back only what editor undo reaches: a Blueprint compile or a level load clears the undo history (rollback then says what could not be undone), saved files stay saved, and assets it created are listed in cleanupCall. A script cannot call run_script, run_recipe, undo, redo or restore_point, and does not start while its caller\'s restore point is open (RESTORE_POINT_OPEN); while another script is still running it waits for that one. The reply: returned and steps (line, capability, result; repeated results grouped).',
    whenToUse: [
      'The same call must run for many actors or assets, or later calls depend on what earlier ones returned: one script instead of a round trip per call.',
      'A failed step should stop the run and undo earlier changes where editor undo allows it.',
    ],
    whenNotToUse: [
      'One call does the job, or the capability takes many targets itself (spawn_batch with actors, set_transform with actors, build_graph with operations).',
      'All changes must be atomic: editor undo cannot reverse every operation or restore files already saved.',
      'Logic the game runs is wanted: write_graph_from_code writes it into a Blueprint.',
    ],
    inputProps: {
      script: { type: 'string', maxLength: CODE_MAX_LENGTH, description: 'The script, statements one after another (; starts a comment to the end of the line). (range n) gives at most 1000 numbers, (range a b) counts from a to b-1. A step\'s field is read by its name wherever the reply holds it (r.count finds r.details.count, and the other way round), also straight off a call or another value ((control_actor.list :limit 5).actors, (nth rows 0).label), its text as r.message; one it left out that the capability declares, or that another row of the same list has (the staticMesh of a component without a mesh), reads as null, or as an empty list; any other stops the script and lists those there are, but inside (return ...), which only reads, it is null with a warning and nothing done is undone for it. (+ a b) adds two numbers, joins text, and joins two lists into one in order, so what two reads found goes to one loop: (+ walls.actors lamps.actors). +, -, *, /, and and or take more than two as well: (+ "Crate_" i "_top"). (% a b) is the remainder, 0 up to b: every third is (== (% i 3) 0). (map item list stmt ... value) runs statements for each item before its value, so one script tries several settings and gathers what each gave: (map v (list 1 2 4) (some.set :value v) (let m (some.measure)) (list v m.peak)). (filter item list stmt ... cond) keeps the items cond holds for: (filter a r.actors (> a.location.z 100)), or what it looks up first: (filter a r.actors (let p (try (inspect.get_property :actorName a.name :propertyName "bOpen") (obj :value false))) p.value). (try value instead) is value, or instead (null when left out) where a step in it answers with an error or a field it reads is not there, for what may be gone by then: (try (inspect.get_property :actorName "Boss" :propertyName "Health") 0), (try ray.actorName ""); an engine error, maxSteps and the deadline still stop the script. A whole test of the game fits one script: (control_editor.play :control "play"), then keys, motion samples and pictures by filename, then (control_editor.play :control "stop"); in an editor others use, options.afterPlay true lets it wait its turn. A Play the script started is ended when the script stops early. An (if cond ...) statement takes (elif cond ...) branches before its (else ...). (nth list i) is the item at place i, the first at 0, for a place counted as the script runs; a written one is read by its name (spots.0). (len list) counts a list, an object\'s fields, or a text\'s characters; (contains text part) finds a part in any case, or a value in a list; (split text by) lists the parts of a text, (nth (split path "/") 3). A place or a turn that comes as a list is read by name too: r.location.x, r.rotation.yaw. Where a value goes (a let, a call\'s :param, an operator), an (if ...) takes both values, (if cond a b), and evaluates only the one cond picks; one without both is refused (SCRIPT_INVALID). Steps before a value go in the same brackets: (let n (let a (nth rows i)) a.label), (if cond step ... a (else step ... b)). In a string in double quotes \\n is a line break, \\t a tab, \\" a quote and \\\\ a backslash; a line break inside the quotes is one too. A script sent all in one line with \\n outside its quotes, escaped once too often, is read as it was meant. Refused before anything runs: SCRIPT_PARSE_ERROR, SCRIPT_INVALID, UNKNOWN_CAPABILITY (a name search does not find), UNDECLARED_PARAMETER and MISSING_REQUIRED_PARAMETER (checked against the capability\'s contract), SCRIPT_UNBOUND_NAME, CONSENT_NOT_LISTED, SCRIPT_STEP_REFUSED. Stopped and rolled back while running: the failed call\'s own error code, SCRIPT_TYPE (an operator or for over the wrong kind of value), SCRIPT_VALUE (a path into a result that holds no such field: the fields it has are named), EXPECTATION_FAILED, ENGINE_ERROR (the engine logged an error during a call, a call that answers later included), SCRIPT_BUDGET, SCRIPT_DEADLINE (past deadlineMs; a call that answers later, such as an import, still running then is the step marked STEP_DEFERRED: its work goes on past the rollback and may finish after the script returns, so read back what it makes, such as asset.list on its folder, before running it again).' },
      destructive: { type: 'array', items: { type: 'string' }, description: 'The capabilities the script calls that ask for consent, by id or alias (control_actor.delete, asset.delete), one that asks for it only with a parameter the script sends included (sample_motion with calls). Naming any makes this run ask for one elevated consent, which covers exactly these; leave it out when no step asks, and the run needs none.' },
      maxSteps: { type: 'integer', minimum: 1, maximum: 1000, description: 'Calls the script may make; default 200. Past it the script stops (SCRIPT_BUDGET) and rolls back.' },
      deadlineMs: { type: 'integer', minimum: 100, maximum: 600000, description: 'Milliseconds from the start after which no further call starts; default 20000. A script still running after 27 s is answered with its task: manage_tools get_task_result reads what it did, cancel_task stops it while it waits and rolls it back. Of that time it may hold the editor for 25 s in all; waiting (for a motion sample, a sound, an import) does not count, so a loop that plays the game, or a Play for a video (filmFrameRate), can use the whole ten minutes; other scripts and Plays wait for it meanwhile. A call that answers later (an import lands on a later tick) is waited for until then, and the script goes on from there: one call can import a file and the next use the asset it made. Past it the script stops (SCRIPT_DEADLINE) and rolls back; values then says how far it got, so a loop that plays the game goes on in the next call.' },
    },
    required: ['script'],
    outputProps: {
      steps: { type: 'array', items: { type: 'string' }, description: 'One line per call of the script, in the order first run: "line N capability ok" ("ok x25" when a loop ran it that often), or "line N capability CODE: message" for the call that stopped the script and for one that failed inside a (try ...).' },
      returned: { type: ['string', 'number', 'boolean', 'array', 'object', 'null'], description: 'The value of (return ...), when the script returned one.' },
      hint: { type: 'string', description: 'Present when destructive was sent for nothing: no step of the script asks for consent, so the next run can leave it out and needs no grant.' },
      stepDetail: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'On a failure: what the call that stopped the script said beside its message, as a direct call of it would (the outputs a node does have, the step a batch stopped at, the packages that are not saved).' },
      values: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'On a failure: what the script\'s names held where it stopped, in numbers (how far a loop got, where an actor stood): each number, true or false and list of up to four numbers, and of an object its fields of those kinds. Text is left out.' },
      gathered: { type: 'array', items: {}, description: 'On a failure inside a (map ...): the values its finished turns gave, in order, so a long measurement is not lost with its last step.' },
      rolledBack: { type: 'boolean', description: 'On a failure: whether everything the script changed was undone.' },
      rollback: { type: 'string', description: 'On a failure: what undoing the script did, or why it could not undo everything.' },
      cleanupCall: { type: 'object', 'x-unreal-reflection-boundary': true, description: 'On a failure: the manage_asset bulk_delete call that removes the assets the script created, which undo does not remove.' },
      notUndone: { type: 'array', items: { type: 'string' }, description: 'On a failure: the assets a step changed without leaving an undo step (not every capability records one; a direct call of such a one answers undo reasonCode NO_UNDO_STEP), as packages. The rollback does not reach them: they stay as the script left them, rolledBack is false, and they are the ones to read back or put right by hand.' },
    },
    outputRequired: ['steps'],
    effect: 'destructive',
    // A step that asks for consent is refused unless destructive names it (McpScriptPolicy.cpp), so a script that names
    // none can do nothing that direct calls without consent could not. The metadata audit (C2) makes this one exception.
    policyOverride: { consent: 'none', consentRaisedBy: { destructive: 'elevated' } },
    costLatency: 'interactive',
    costResources: 'medium',
    editorStates: ANY_EDITOR_STATE,
    exampleInput: {
      action: 'run_script',
      script: '(let crates (control_actor.list :filter "Crate"))\n(for c crates.actors\n  (if (< c.location.z 0)\n    (control_actor.set_transform :actorName c.name :location (obj :x c.location.x :y c.location.y :z 50))))\n(expect "Crate1.location.z in 0..100")\n(return crates.count)',
    },
    exampleOutput: {
      success: true,
      message: 'The script ran 2 step(s).',
      steps: ['line 1 control_actor.list ok', 'line 4 control_actor.set_transform ok'],
      returned: 2,
    },
  }),
];
