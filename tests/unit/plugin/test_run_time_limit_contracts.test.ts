// run_tests stops a test still running past timeoutSeconds and counts it failed. A test that holds the game thread
// through its whole run cannot be stopped: the held-out search test ran its eight minutes, every check holding, and
// its row said "Stopped after 60 s (timeoutSeconds)" beside durationSeconds 472. The note now tells the two apart.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const tests = readFileSync('plugins/EngineWire/Source/EngineWire/Private/Domains/SystemControl/McpSystemTestRun.cpp', 'utf8').replace(/\r\n/gu, '\n');

describe('a test past its time limit', () => {
  const tick = tests.slice(tests.indexOf('bool McpTickTestRun('));

  it('is stopped only when it still had work queued', () => {
    expect(tick).toMatch(/if \(bTimedOut\) \{\s*bStopped = !\(Framework\.ExecuteLatentCommands\(\) && Framework\.ExecuteNetworkCommands\(\)\);\s*Framework\.DequeueAllCommands\(\);/u);
  });

  it('is counted failed either way, with a note that says which it was and whether its own checks held', () => {
    expect(tick).toContain('const bool bPassed = McpTestSucceeded(*Run.Current) && !bTimedOut;');
    expect(tick).toContain('TEXT("Stopped after %.0f s (timeoutSeconds).")');
    expect(tick).toContain('Finished by itself after %.0f s, past timeoutSeconds %.0f');
    expect(tick).toContain('bOwnChecksHeld ? TEXT("held") : TEXT("failed")');
  });
});
