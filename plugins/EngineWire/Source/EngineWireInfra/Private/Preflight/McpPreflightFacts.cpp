// Copyright (c) 2025 EngineWire Contributors
//
// What rule set submit.dl is told (McpPreflight.h): each package's state, place in the change and references here and
// at head, every package under the roots marked managed (references into the roots are judged; an actor's own file is
// under the root its map is under), and each head the rules need that was not read. A caller held to paths is told
// about its own packages only (an actor's own file is its map's): the others, and every reference to one, are taken
// out first, so no verdict, count or conflict comes from content it may not see.

#include "Preflight/McpPreflight.h"

namespace McpPreflight
{
namespace
{
McpDatalog::FValue PfFactSym(const FString& Text) { return McpDatalog::FValue::Symbol(Text); }
} // namespace

void KeepPermitted(FRead& Read, TFunctionRef<bool(const FString&)> Permits)
{
	auto Hidden = [&Permits](const FString& Package) { return !Permits(JudgedAs(Package)); };
	Read.Packages.RemoveAll([&Hidden](const FPackage& P) { return Hidden(P.Package); });
	Read.Unchanged.RemoveAll(Hidden);
	for (FPackage& P : Read.Packages)
	{
		P.Deps.RemoveAll(Hidden);
		P.HeadDeps.RemoveAll(Hidden);
		if (!P.Map.IsEmpty() && Hidden(P.Map))
		{
			P.Map.Reset();
		}
	}
}

McpDatalog::FFactSet Facts(const FRead& Read)
{
	McpDatalog::FFactSet Out;
	TSet<FString> Judged;
	auto Manage = [&](const FString& Package) {
		if (!Judged.Contains(Package) && UnderRoots(Package, Read.Roots))
		{
			Judged.Add(Package);
			Out.Add(TEXT("managed"), {PfFactSym(Package)});
		}
	};
	for (const FPackage& P : Read.Packages)
	{
		const McpDatalog::FValue Name = PfFactSym(P.Package);
		Manage(P.Package);
		if (!P.Op.IsEmpty()) Out.Add(TEXT("change"), {Name, PfFactSym(P.Op)});
		Out.Add(TEXT("state"), {Name, PfFactSym(P.File.Class), PfFactSym(P.File.State.Who)});
		if (P.bOnServer) Out.Add(TEXT("on_server"), {Name});
		if (P.bLocal) Out.Add(TEXT("local"), {Name});
		if (P.bModified) Out.Add(TEXT("modified"), {Name});
		if (P.bDiffers) Out.Add(TEXT("differs"), {Name});
		if (P.bUnsaved) Out.Add(TEXT("unsaved"), {Name});
		if (!P.Map.IsEmpty()) Out.Add(TEXT("actor_of"), {Name, PfFactSym(P.Map)});
		if (P.NeedsHead() && !P.bHeadRead) Out.Add(TEXT("head_unread"), {Name});
		for (const FString& Dep : P.Deps)
		{
			Out.Add(TEXT("dep"), {Name, PfFactSym(Dep)});
			Manage(Dep);
		}
		for (const FString& Dep : P.HeadDeps)
		{
			Out.Add(TEXT("head_dep"), {Name, PfFactSym(Dep)});
			Manage(Dep);
		}
	}
	return Out;
}
} // namespace McpPreflight
