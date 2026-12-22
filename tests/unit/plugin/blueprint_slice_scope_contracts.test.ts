// slice_variable, slice_function and explain_* looked for a member's nodes by loading every Blueprint under /Game, up to
// maxBlueprints: 18 s to find four nodes, and in a larger project the Blueprints that hold them could be among those left
// out. Only a Blueprint that refers to the Blueprint the member comes from, or to a child of it, can name it, and the asset
// registry says which do without loading one.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (file: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/BlueprintGraph/Slice/${file}`, 'utf8').replace(/\r\n/gu, '\n');

describe('the Blueprints a slice reads', () => {
  const scope = read('McpBPSliceScope.cpp');

  it('are those that refer to the owner, to a child of it at any depth, or to the redirector a rename left', () => {
    const referrers = scope.slice(scope.indexOf('TSet<FName> ReferrersOf('), scope.indexOf('} // namespace\n'));
    expect(referrers).toContain('for (int32 At = 0; At < Family.Num(); ++At)');
    expect(referrers).toContain('Registry().GetReferencers(Member, Packages);');
    expect(scope.slice(scope.indexOf('bool LeadsTo('), scope.indexOf('TSet<FName> ReferrersOf('))).toContain('Asset.IsRedirector() || (Asset.GetTagValue(FBlueprintTags::ParentClassPath, Class)');
    expect(referrers).toMatch(/if \(!Family\.Contains\(Package\) && LeadsTo\(Package, Member\)\)\s*\{\s*Family\.Add\(Package\);/u);
  });

  it('are the open ones too, which may hold nodes not saved yet, and all of them while the registry still loads', () => {
    expect(scope).toContain('const bool bAll = Registry().IsLoadingAssets();');
    expect(scope).toMatch(/Asset\.IsAssetLoaded\(\) \? Cast<UBlueprint>\(Asset\.GetAsset\(\)\)\s*: bAll \|\| Referrers\.Contains\(Asset\.PackageName\) \? Load\(Asset\) : nullptr;/u);
  });

  it('count toward maxBlueprints only when they had to be loaded, and the reply says when some were left out', () => {
    const load = scope.slice(scope.indexOf('UBlueprint* FScope::Load('), scope.indexOf('TArray<UBlueprint*> FScope::Of('));
    expect(load).toMatch(/if \(Loaded\.Num\(\) >= MostLoaded\)\s*\{\s*Skipped\.Add\(Asset\.PackageName\);\s*return nullptr;/u);
    for (const file of ['McpBPSlice.cpp', 'McpBPSliceCalls.cpp']) {
      expect(read(file), file).toContain('Scope.Describe(Folder.Path, *Result);');
      expect(read(file), file).toContain('*Scope.LeftOut()');
    }
  });

  it('are those that can name the member, not the Blueprint asked about: a parent declares it, or an interface', () => {
    // An inherited variable answered "0 writers" while the parent's own graph set it, and explain_variable concluded
    // that nothing could make it change.
    const named = scope.slice(scope.indexOf('TSet<FName> NamedFor('), scope.indexOf('TSet<FName> ReferrersOf('));
    expect(named).toContain('if (UBlueprint::GetBlueprintFromClass(Class) && Declares(*Class, Member))');
    // The interfaces are asked of the Blueprint. The skeleton class, which every other question here goes to, is made
    // without them: a call through an interface was no call of the Blueprint that implements it.
    expect(named).toMatch(/for \(const UClass\* Each : InterfacesOf\(Blueprint\)\)[\s\S]*?Each->FindFunctionByName\(Member\)/u);
    expect(scope).toContain('FBlueprintEditorUtils::FindImplementedInterfaces(Blueprint, true, Found);');
    expect(scope.slice(scope.indexOf('bool CanMean('), scope.indexOf('const UClass* DeclaredInCode('))).toContain('InterfacesOf(Owner)');
    expect(scope).not.toContain('ImplementsInterface(');
    expect(scope).toMatch(/for \(const FName Named : bAll \? TSet<FName>\(\) : NamedFor\(Owner, Member\)\)\s*\{\s*Referrers\.Add\(Named\);\s*Referrers\.Append\(ReferrersOf\(Named\)\);/u);
    expect(read('McpBPSliceWriters.cpp')).toContain('Scope.Of(const_cast<UBlueprint*>(Entry.Blueprint), Entry.Name)');
    expect(read('McpBPSlice.cpp')).toContain('&& CanMean(Var->GetVariableSourceClass(), Owner);');
    expect(read('McpBPSliceCalls.cpp').match(/CanMean\(/gu)).toHaveLength(2);
  });

  it('cannot show what C++ does with a member it declares, and the reply says so', () => {
    for (const file of ['McpBPSlice.cpp', 'McpBPSliceCalls.cpp']) expect(read(file), file).toContain('C++ declares it (%s)');
    expect(read('McpBPExplain.cpp')).toContain('C++ declares it, so code can change it');
  });

  it('are all read before a row is written: a row can load more of them', () => {
    expect(read('McpBPSlice.cpp')).toMatch(/\(bSet \? Sets : Gets\)\.Emplace\(Blueprint, Node\);[\s\S]*?WriterRows\(Sets, Scope\);/u);
    expect(read('McpBPSliceCalls.cpp')).toMatch(/Callers\.Emplace\(Blueprint, Call\);[\s\S]*?Out\.Callers = WriterRows\(Callers, Scope\);/u);
  });
});
