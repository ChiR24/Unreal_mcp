# CAPABILITY RECORDS — CONTRACT SOURCE OF TRUTH + GENERATION PIPELINE

Contract records are hand-authored here. Everything downstream is generated. A hand edit to a generated file is overwritten on the next `registry:generate` and fails the drift gates.

## STRUCTURE
```
capabilities/
|-- records/                      # HAND-EDIT ZONE
|   |-- aggregate.ts              # ALL_CAPABILITY_RECORDS (folded); asserts ALL_CAPABILITY_RECORD_COUNT (795 on 2026-12-22)
|   |-- unfolded.ts               # every authored source before folding (tests read it)
|   |-- parent-metadata.ts        # parent tool metadata
|   |-- compensation.ts           # behavior.compensation (inverse capability or cleanup note)
|   |-- core/builder.ts           # buildCoreRecord(): declare deltas only
|   |-- shared/fold*.ts           # applyFolds(): folds sibling records into one family
|   |-- folds/<parent>.folds.ts   # fold specs (data): primary, selector, members
|   `-- <parent>/                 # per-parent record dirs; gameplay/<parent>/ for the 8 gameplay parents,
|                                 #   world/<parent>.*.data.ts for manage_geometry, manage_level_structure, manage_pcg
|-- generated/                    # NEVER HAND-EDIT, untracked: canonical-registry.generated.{ts,json},
|                                 #   capability-cost-index.generated.ts, parent-tool-definitions.generated.ts
`-- model.ts  parser.ts  identifiers.ts  hashing.ts  record-*.ts
```
Generators: `scripts/generate-canonical-registry.ts` (+ `scripts/canonical-registry/`), `scripts/generate-gateway-manifest.ts`; `npm run generate` runs both, and `npm install` runs it.

## GENERATED — NEVER HAND-EDIT
Untracked (`.gitignore`), made by `npm run generate`:
- `capabilities/generated/*` (4 files)
- `src/gateway/gateway-manifest.generated.json`

Committed (the plugin builds from them, and the reference is read on GitHub):
- `docs/action-reference.generated.md`, `docs/extension-records.schema.generated.json`
- plugin `Private/MCP/Tools/McpGeneratedParentRegistry.cpp`
- plugin `Private/MCP/Generated/McpGeneratedCapabilityShards.h` + one `McpCapShard<Parent>.cpp` per parent (24 files; MSVC-chunked at 4,000-char literals)

## THE RECORD
`CapabilityRecord = CapabilityRecordSource & { hashes }`. Source fields: `id`, `aliases`, `legacyIds`, `discovery` (domain/family/topics/summary/whenToUse/whenNotToUse; `composes?`, the lower-level capabilities it plans and applies as one job; `intent`, its intent family, derived by `records/intents.ts` where a source names none), `schemas` (input + output, Draft 2020-12), `examples`, `availability` (requiredPlugins, editorStates, roles? — the engine roles (`Resources/EngineRoles/*.json`) the handler reaches by reflection; one that resolves to nothing on the running engine reads the record unavailable and refuses it `FEATURE_UNAVAILABLE`; compiled? — the `MCP_COMPILED_FEATURE` names the handler's compile guards register, with the same effect for a build without one; switches? — the opt-in integrations it belongs to (`EpicMcp`): while one is off the record is out of the catalog and refused `SWITCHED_OFF`. No record carries the old `minEngineVersion` gate, and `no_version_checks.test.ts` keeps it so), `behavior` (effect, idempotency, longRunning, safeToRetry, compensation?, readBack? = reply fields a write is compared with), `policy` (requiredScope, consent, dataAccess, raisedBy? and consentRaisedBy? = input params that demand a stricter scope or consent as well when sent; a fold merges them), `cost` (latency, resources), `routing` (parentTool, dispatchAction, dispatchBy?).

Declare exactly what the C++ handler reads and emits. The gateway validates strictly (undeclared param → `UNDECLARED_PARAMETER`), and `npm run test:params` (strict) fails on a case param no schema declares or an optional param no case covers.

A schema `default` is no note to the reader: the gateway writes it into `params` before the handler sees them, so `HasField` is true for it. Give one only where leaving the parameter out means exactly that value. On an edit it would overwrite what is there, and `asset.list`'s overruled the caller's cursor and `pagination.limit`; name the default in the description instead.

Every input string with no `maxLength`, a free-form object's included, is held to 959 characters (`DEFAULT_STRING_MAX_LENGTH`: the 1023 an FName holds, less 64 for the prefixes and suffixes handlers and the engine add to a name; a longer FName closes the editor). A parameter whose handler keeps code or prose as text, never as a name, declares more: `codeStr` / `proseStr` (`shared/schema-props.ts`). Output schemas are not held to the default.

## FOLDED FAMILIES (read before adding an action)
795 records fold 1,797 authored sources; 242 are folded families (220 dispatch through a selector, 22 are pure-alias folds), and 1,980 `{tool, action}` pairs stay callable (2026-12-22). `records/folds/<parent>.folds.ts` lists, per family, the primary action, a selector parameter (`kind`, `edit`, `setting`, ...) and the member each selector value dispatches to (one family, `manage_level_structure.create_volume`, is authored in its data file instead, `records/world/manage-level-structure.volume.data.ts`, with `folded` and `dispatchBy` given to the builder); `routing.dispatchBy` maps selector → bridge action, and each former name is a `legacyIds[]` entry carrying `folded: { <selector>: <value> }` pins that the gateway injects before validation, plus the `aliases` that member declared (a call by one runs that member as its old name does; the primary's own aliases stay on the record alone). A family whose primary is one of its members keeps the selector optional with that member as default. Members must share effect, policy, availability, family and id namespace (`applyFolds` throws otherwise). A spec's `topics` come first and its members' own topics follow (search reads them all), and `routing.dispatchBy.declaredBy` names the variants that declare each parameter the members do not all share, which describe shows as `variants` on that parameter. The fold writes the rest of a member's own contract there too, which a describe of that one member shows: `requires`, `outputsBy` (the outputs its record declares and those its examples show), `examples` (its record's first example as a call of the family) and `describedBy` (its own description of a parameter, where that is not the first member's, which the union keeps). So a member record's example must be a call that member accepts (it sends what the member requires and nothing only a sibling reads, or the record does not parse), and each parameter is described for that member alone. A family authored as one record (`world/builder.ts` `dispatchBy`: the volume classes) states `declaredBy` and `examples` itself.

A family's discovery summary is the spec's `summary`; each member's own summary goes under the selector parameter's description, one line per variant (`value: summary`, a sibling action name rewritten to `selector=value`). That line is where a member's defaults, replies and refusals reach a caller, so write member summaries in full; search scores the spec summary, topics and whenToUse, never parameter descriptions.

To add an action to an existing family, author its record in `<parent>/` and add it to the family spec (a new selector value, or an `aliasMembers` entry). A brand-new operation is a new record, left unfolded. An old name listed plainly in `aliasMembers` is taken for the twin of the variant an omitted selector runs: its when-to-use lines and examples are shown as that variant's. One that dispatches as another variant does goes in the map form (`aliasMembers: { as: 'save_level_as' }`), which gives it that variant's value; the fold refuses a plain one whose `dispatchAction` is another variant's.

## ADDING / CHANGING A CONTRACT
1. Author via `buildCoreRecord(spec)` (or the parent's builder); export it into `records/aggregate.ts`.
2. A new folded record changes `ALL_CAPABILITY_RECORD_COUNT`; fix the records or folds on a mismatch, never the constant to silence it.
3. `npm run registry:generate`, then `registry:check` and `manifest:check` (both CI gates).
4. Add or update the integration case under `tests/mcp-tools/` so `test:params` covers every optional param.

## RETRIEVAL
- Ranking (`MCP/Gateway/McpNativeGatewaySearch.h`): the match rules below and field-weighted BM25 (`Search/McpSearchBm25.h`) find the candidates, and learned weights (`Search/McpSearchRerank.h`) order them. Once the dense encoder has loaded (bge-small-en-v1.5, `Search/Dense/`) its similarity joins the features and brings in records no word of the request names, and a cross-encoder (ms-marco-MiniLM-L-6-v2, a second model that has to load as well) reads the first ten again for a request of three words or more when the ranking is unsure; until the dense encoder loads, the reply's `ranking` is `lexical`. The record text below feeds all of them.
- `discovery.topics` is the search vocabulary (rule weight 12 in `McpNativeGatewaySearchMatch.cpp`). Declare 3-6 phrases a caller types, not copies of the action name.
- When the caller's verb is not in the action name (`move actor` vs `set_transform`), declare an alias id (`aliases: ['control_actor.move_actor']`). Aliases must be unique across ids and aliases: the catalogue schema refuses a collision when the registry is generated, and native execute answers `ALIAS_CONFLICT` for an alias two records share.
- The id rule (50 a word) scores the words of the record's own action, the words its domain or family names too, and the one alias that adds the most (`McpSearchActionWords`). Words spread over several other aliases score nothing, so a folded family does not collect a request word by word and an alias buys no single words; they still count as named for the full-coverage bonus. In a request that opens with an action verb, an alias scores its generic words (those the actions of 10 or more parent tools hold: create, set, actor, mesh, component) only when the request holds a word that sets the alias apart, so `create_spline_mesh_component` does not answer "create actor with mesh component"; give the generic owner the phrase as a topic.
- Search adds a full-coverage bonus (100) when every word of a multi-word request is named by a record's names, family, domain or topics; summary and whenToUse prose never count. A topic phrase that holds all of a caller's words beats a sibling family whose member names match only some of them. A topic that holds the whole request as written, on word boundaries, adds 50 more (`McpSearchPhraseTopicBonus`): "tag an asset" reaches `set_metadata`, not `query_asset` through its `find_by_tag` name, and "link pins" is not in `unlink pins`.
- `tests/eval/native-ranker.ts` (the match rules) and `native-rerank.ts` (BM25 and the lexical reranking) are TypeScript copies of the native search: they read the word lists and the BM25 and reranker weights from the C++, while the match rules' weights and bonuses are constants that `native-gate.test.ts` pins to the C++ (change both together). That test also holds them to the corpus floors; `plain-probe.test.ts` and `wording-probe.test.ts` hold floors on plain requests and on requests in a user's own words, `confident-hit.test.ts` the precision of the first row's ready execute call, `multi-write-probe.test.ts` the multi-property writes, and `unclear.test.ts` the word half of `noClearMatch` (requests search answers are not told that nothing matches, the jobs of `unclear-probe.data.ts` are: a capability that comes to do one takes it off that list) (`npm run eval:check`; the dense half is not mirrored). Raise a floor when a change gains cases, never lower one to pass.

## ANTI-PATTERNS
- Editing any `*.generated.*` or plugin `McpGenerated*` by hand.
- Bumping `ALL_CAPABILITY_RECORD_COUNT` to silence a mismatch.
- Emptying `legacyIds`: the record would drop out of the action enum and the legacy-pair index.
- Declaring params the handler never reads, or leaving out ones it does.
