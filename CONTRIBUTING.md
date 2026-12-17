# Contributing to Unreal Engine MCP Server

Thank you for your interest in contributing! This document provides guidelines and instructions for contributing.

## 📋 Table of Contents

- [Code of Conduct](#code-of-conduct)
- [Getting Started](#getting-started)
- [Development Workflow](#development-workflow)
- [Pull Request Process](#pull-request-process)
- [Coding Standards](#coding-standards)

## Code of Conduct

Please be respectful and constructive in all interactions. We're building something together.

## Getting Started

### Prerequisites

- **Node.js** 20.19+
- **Unreal Engine** 5.0-5.9 (for live testing and for building the plugin)
- **Git**

### Setup

1. Fork and clone the repository:
   ```bash
   git clone https://github.com/ChiR24/Unreal_mcp.git
   cd Unreal_mcp
   ```

2. Install dependencies (this also generates the TypeScript registry and the gateway manifest, which git does not
   track):
   ```bash
   npm install
   ```

3. Build the project:
   ```bash
   npm run build
   ```

4. Run the unit tests (no Unreal needed):
   ```bash
   npm run test:unit
   ```

## Development Workflow

### Branch Naming

Use descriptive branch names:
- `feat/add-new-tool` - New features
- `fix/connection-timeout` - Bug fixes
- `docs/update-readme` - Documentation
- `refactor/cleanup-bridge` - Code refactoring

### Running Tests

```bash
# Unit tests (CI-compatible, no Unreal needed)
npm run test:unit

# Live tests (requires Unreal Editor running with plugin; set UE_PROJECT_PATH to its project)
npm run test:all
```

### Building

```bash
npm run build        # Full build (TypeScript)
npm run build:core   # TypeScript only
```

### Adding a verifier or a generator

A verifier proves something about a level or a project and changes nothing; a generator builds content. Ship the
verifier first: it is the generator's acceptance test.

1. **Check the engine API.** Read every engine call the feature makes against the engine source of each supported
   version. A difference between versions goes behind a macro in `Core/Compatibility/`, never in the feature.
2. **Build a passing and a failing fixture for each verdict.** Logic that needs no level (a search, a solver, a
   graph) gets known-answer automation tests (`EngineWire.<Domain>.<Feature>`) beside its code. Behavior on real
   collision, navigation or Play gets a fixture that the integration test builds in the running editor, far from
   anything else in the level.
3. **Ship the verifier.** It is read-only and answers with evidence (the play that reaches the goal, the faces that
   overlap). When it cannot prove an answer, because a budget ran out, a search was cut short or the area searched
   ended before the floor did, it says `inconclusive`. It never reports a failure it did not prove.
4. **Ship the generator.** It runs its verifier on what it built and returns that proof in its reply (for example,
   `generate_dungeon` checks each layout with a search over the grid, builds it, then runs `verify_lock_and_key` on
   the level's collision). A request that cannot be met returns why, such as the rules that conflict, not a
   best effort. Solver-backed generators use `McpAsp` (the EngineWireASP module, over EngineWireClingo): guard each rule with `rule(Name)`
   and solve with every rule assumed, so an impossible request comes back as the rules in conflict.
5. **Register it and add integration cases.** Add the capability record under
   `src/tools/catalog/capabilities/records/`, update `ALL_CAPABILITY_RECORD_COUNT`, and regenerate with
   `npm run generate` and `npm run headers:generate` (the TypeScript registry and gateway manifest are untracked
   build output; the C++ shards and docs it writes are tracked). Add cases to `tests/mcp-tools/<domain>/` for
   each verdict and each refusal, with every optional parameter on a success path (`npm run test:params` checks).
6. **Record the evidence.** Run it in a live editor: the integration file, the automation tests
   (`system_control` `run_build` with `kind: tests` and a filter), and the timings. An engine version not run is
   reported as not run.

## Pull Request Process

### Before Submitting

1. ✅ Run `npm run lint` and `npm run type-check`, and fix any issues
2. ✅ Run `npm run test:unit`, and after a record change `npm run registry:check`, `npm run manifest:check` and
   `npm run test:params`
3. ✅ Build the plugin and try the change in a running editor when it touches C++
4. ✅ Update documentation if adding new features
5. ✅ Update `CHANGELOG.md` under `[Unreleased]`

### PR Title Format

We use [Conventional Commits](https://www.conventionalcommits.org/). PR titles must follow this format:

```
<type>: <description>

Examples:
feat: add new animation blending tool
fix: resolve WebSocket connection timeout
docs: update installation instructions
refactor: simplify blueprint graph handler
```

**Types:** `feat`, `fix`, `docs`, `style`, `refactor`, `perf`, `test`, `build`, `ci`, `chore`, `revert`

### Review Process

1. All PRs require at least one approval
2. CI must pass (the lint job with its checks and unit tests, and the build matrix; CodeQL runs on pushes and pull requests to `main`)
3. Maintainers may request changes

## Coding Standards

### TypeScript

- Use strict TypeScript (`strict: true`)
- Prefer `async/await` over raw Promises
- Use descriptive variable names
- Add JSDoc comments for public APIs

### C++ (Plugin)

- Follow Unreal Engine coding standards
- Use `UPROPERTY`/`UFUNCTION` macros appropriately
- Keep thread safety in mind for async operations

### File Organization

```
src/
├── cli.ts, proxy/      # the stdio proxy in front of the plugin's /mcp, plus doctor and init
├── tools/catalog/      # capability records: every contract is generated from them
├── gateway/            # the gateway manifest's types
├── services/           # telemetry schema (a generator input)
└── utils/              # console command policy rules, config, logging, ordering

plugins/
├── EngineWire/         # the C++ editor plugin: all the work, and the native /mcp server
├── EngineWire<Name>/   # bridge plugins: actions that link one optional engine plugin
└── EngineWireRuntime/  # opt-in reads of, and key presses in, a running Development or Test game
```

The area guides (`AGENTS.md` at the root and in each area) say where each kind of change goes.

## Questions?

- Open a [Discussion](../../discussions) for questions
- Open an [Issue](../../issues) for bugs or feature requests

Thank you for contributing! 🎮
