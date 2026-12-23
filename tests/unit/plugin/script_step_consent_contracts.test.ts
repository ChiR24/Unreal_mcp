// A step of a script carries no consent of its own: a capability that asks for it must be named in destructive, and the
// run's one grant covers those. The step check asked by capability alone, so consent that only a parameter raises
// (sample_motion's calls run functions, a graph write's replace removes nodes) was never asked for: save_recipe, which
// needs a grant only when destructive names something, ran such a step in its tests with no consent at all.
//
// With every step that asks on the list, a script that lists none can do nothing direct calls without consent could not.
// Yet run_script always asked for an elevated grant: of 106 recorded runs 87 listed nothing, and 65 describes did nothing
// but fetch a grant.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const scripts = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/Scripts/${file}`, 'utf8').replace(/\r\n/gu, '\n');
const policyOf = (id: string): { consent: string; requiredScope: string; consentRaisedBy?: Record<string, string> } => {
  const registry = JSON.parse(readFileSync('src/tools/catalog/capabilities/generated/canonical-registry.generated.json', 'utf8')) as {
    records: { id: string; policy: { consent: string; requiredScope: string; consentRaisedBy?: Record<string, string> } }[];
  };
  const record = registry.records.find((each) => each.id === id);
  if (!record) throw new Error(`no record ${id}`);
  return record.policy;
};

describe('the consent of a script\'s steps', () => {
  it('is judged with the parameters a step is sent, as the gate judges a direct call', () => {
    const policy = scripts('McpScriptPolicy.cpp');
    expect(policy).toMatch(/Request\.Payload = Params;\s*const FMcpCapabilityDemand Demand = McpPrequeueGate::ResolveDemand\(Request\);/u);
    expect(policy).toMatch(/if \(Allowed\.Contains\(CapabilityId\) \|\| !Asks\(CapabilityId, Params, RaisedBy\)\)/u);
    expect(policy).toContain('return Demand.CapabilityId.IsEmpty() || !Demand.ConsentMode.Equals(TEXT("none"), ESearchCase::IgnoreCase);');
  });

  it('is checked before anything runs, a value not known yet taken to ask, and again when the step is about to run', () => {
    const check = scripts('McpScriptCheck.cpp');
    expect(check).toContain('Values->SetField(Param, EvalAtom(Form.Items[At + 1], FNames(), Value, Unknown) ? Value : MakeShared<FJsonValueBoolean>(true));');
    expect(check).toContain('const FString Why = StepRefusal(Id, Values, Allowed, StepCode);');
    const call = scripts('McpScriptCall.cpp');
    expect(call).toContain('const FString Why = StepRefusal(Plan.CapabilityId, Plan.Arguments, Allowed, Code);');
    expect(call.indexOf('StepRefusal(Plan.CapabilityId')).toBeLessThan(call.indexOf('return Dispatch(Form.Line, Plan,'));
  });

  it('puts a step a parameter made ask on the list of a recipe made from past calls', () => {
    expect(scripts('McpRecipeInduceScript.cpp')).toContain('McpScript::AsksConsent(Call.Capability, Call.Params)');
  });

  it('makes a run ask for a grant only when destructive names a step, and keeps the scope it needs', () => {
    expect(policyOf('system_control.run_script')).toMatchObject({ consent: 'none', requiredScope: 'destructive', consentRaisedBy: { destructive: 'elevated' } });
    expect(policyOf('system_control.save_recipe').consentRaisedBy).toEqual({ destructive: 'elevated' });
    // A recipe's list is in its file, which the gate does not read.
    expect(policyOf('system_control.run_recipe')).toMatchObject({ consent: 'elevated', requiredScope: 'destructive' });
  });
});
