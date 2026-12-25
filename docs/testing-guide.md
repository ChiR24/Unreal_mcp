<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/testing-dark.avif">
    <img src="../Public/docs/testing.webp" alt="Thousands of people seen from above. Their black umbrellas spell ALL BUT ONE. Far to the side, alone in the crowd, one person holds a red one." width="100%">
  </picture>
</p>

# Testing Guide

Which suite finds what, how to run it, and how to read the one that turns red.

## Overview

| Suite | What it covers | Needs Unreal? |
|-------|----------------|---------------|
| [**Unit**](#unit-tests) (Vitest) | `src/**/*.test.ts` and `tests/unit/**/*.test.ts`: capability records, the stdio proxy, packaging helpers and source contracts that read C++ without compiling it. These tests do not emulate an Unreal server | No |
| **Search eval** | The search-ranking corpus and probes, over TypeScript copies of the native ranker (`tests/eval/`). Its floors: [Performance and evidence](performance-and-evidence.md#search-ranking-gated-in-ci) | No |
| [**Native automation**](#native-tests) | The plugin's own C++ tests (`EngineWire.*` in the Session Frontend), and the play tests a call kept with `options.expect` (`EngineWire.Generated.<id>`) | Yes |

## Commands

**Tests:**

| Command | Runs | Needs Unreal? |
|---------|------|---------------|
| `npm test` or `npm run test:unit` | Vitest unit tests | No |
| `npm run eval:check` | Search-ranking corpus | No |
| `npm run native:check -- -EngineRoots <root>[,<root>]` | Builds the plugin against each engine root and runs its own tests headless, on Windows | Yes |

**Checks**, none of which needs Unreal:

| Command | Fails when |
|---------|------------|
| `npx eslint . --max-warnings=0` | the linter has so much as a warning |
| `npm run type-check` | TypeScript in `src/`, `tests/` or `scripts/` does not type-check |
| `npm run registry:check` | a tracked registry or reference target is missing or differs from the records. The ignored TypeScript and JSON outputs are refreshed. CI also checks whether generation changed the checkout |
| `npm run headers:check` | the generated C++ headers (console policy, telemetry) differ from their source |
| `npm run tiers:check` | a module of the plugin depends on one it may not |
| `npm run caps:check` | a reply that caps a list does not say how many entries it left out |
| `npm run names:check` | a value has two names in two replies |
| `npm run version:check` | the version files disagree |

## Unit tests

Use a development Node version supported by the lockfile, such as Node 24 or 26. Node 20.19 is the minimum for the packaged proxy, not a supported Vitest 5 runtime.

```bash
npm run test:unit            # run once
npm run test:unit:watch      # watch mode
npm run test:unit:coverage   # with coverage
npx vitest run tests/unit/<file>.test.ts   # one file
```

The catalog checks compare the TypeScript records with the generated JSON and decoded native shards. They also check the action reference's public pairs, example inputs and outputs, and member-specific requirements. They do not execute the examples in an editor.

The source contracts in `tests/unit/plugin/` check the plugin without compiling Unreal. They cover include paths, the 250-pure-line limit for handwritten plugin sources and the 25-file limit per folder under the core module's `Private/`. See the [contract guide](../tests/unit/plugin/AGENTS.md) for exact scope.

## Native tests

They run what the plugin does, in the editor: write one beside the code it tests (`<Name>Tests.cpp`), named `EngineWire.<Domain>.<Feature>`. A test can run a handler and read its reply with `McpCaptureResponse` (`Domains/GAS/McpGASEffectValuesTests.cpp` is a small example).

Without a window, in a project you can throw away:

```bash
UnrealEditor-Cmd "/path/to/Scratch.uproject" -ExecCmds="Automation RunTests EngineWire.GAS; Quit" -unattended -nullrhi -EngineWireIsolatedTests
```

Many of them change what the whole editor shares: the open level, the undo history, files under `Saved/`. Those fail at once without the last flag, so they never run in an editor somebody works in. There, `system_control` `run_build` with `kind: tests` and a `filter` runs your project's tests and leaves EngineWire's own out.

A plugin used from a clone needs the OR-Tools CP-SAT libraries fetched once (`npm run ortools:fetch`), or calls that use the layout engine's solver answer that OR-Tools is not installed.
