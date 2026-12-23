# TEST KNOWLEDGE BASE

Vitest tests for the capability records, the stdio proxy and the plugin's source contracts, and the search eval. They run without Unreal. What the plugin does is tested by its own native automation tests (`EngineWire.*`), which live with the C++. No mocks or fakes: there is no mock connection, fake upstream or in-memory server.

## STRUCTURE
```text
tests/
|-- eval/                           # search retrieval gates over TypeScript copies of the native ranker (`npm run eval:check`, own vitest config)
`-- unit/                           # Vitest behavior, security, routing, and source contracts
```

Record tests look records up through `unit/support/capability-index.ts` (which also fails on an alias or tool+action pair two records claim) and check examples and schemas with `unit/support/schema-validate.ts`.

A test may take 120 s (`vitest.config.ts` `testTimeout`): many read every source file of the plugins.

## COMMANDS
```bash
npm run test:unit          # Vitest: src/**/*.test.ts and tests/unit/**/*.test.ts (npm test runs the same)
npm run eval:check         # the search eval
```

## SOURCE-CONTRACT TESTS
- Many `unit/plugin/*contracts.test.ts` cases read C++/C# files and assert required or forbidden source patterns.
- Structure tests enforce responsibility boundaries, resolvable local includes, naming rules, and the 250 pure-line ceiling.
- When moving or renaming implementation files, update contract paths and assertions only when the intended invariant changed.
