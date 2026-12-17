// Copyright (c) 2025 EngineWire Contributors
//
// Rule set submit.dl judged on facts (McpPreflight.h).
//   Seeded: each conflict a change can carry (another holds a file of it, a file behind the server, an asset left out
//   that the change needs, a deletion the server's head still refers to, a rename's fixed referencer left out, an
//   actor's file without its new map, a reference to nothing, unsaved changes) is predicted, with its kind.
//   Clean: the same changes made whole (the dependency added, the referencer in, a redirector left, the map in), an
//   actor's own file while another holds the map (one file per actor), and a break already on the server are not
//   blocked.
//   Unchecked: a file the provider gave no state for, or the unread head of a file outside a change that deletes a
//   package, leaves the verdict unchecked (never clean) with its warning. An unread head that cannot hide a conflict
//   (the change's own, which can only add one, or another's while nothing is deleted) is warned and leaves it as judged.
//   Random: on 300 random projects (packages here and on the server, changed, behind, deleted, with references here
//   and at head), the breaks the rules find are exactly those an independent replay of the head before and after the
//   submit finds, and the verdict is blocked exactly when one exists or a file of the change is held elsewhere.
//   Packages: MapOfExternal finds a one-file-per-actor package's map; such a package is judged as its map (JudgedAs),
//   so it lies under its map's root and no other; RootFolders reads a root's own folder and its actors' and objects'
//   mirrors, also where none is on disk (a level whose actors were all deleted, the folder with them), unless a root
//   holds them already.
//   Providers: Subversion and Perforce status a folder gone from disk, Git stamps no state and fetches a revision as
//   Synchronous; a file gone from disk counts while its provider reported it in this call and still holds it.

#include "Preflight/McpPreflight.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Datalog/McpRuleSets.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreflightTest, "EngineWire.Infra.Preflight", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPreflight::PreflightTesting
{
using McpDatalog::FValue;

/** A small project written as facts: Add(name, on server, here, op, class) and references. */
struct FWorld
{
	McpDatalog::FFactSet Facts;
	void Pkg(const FString& P, bool bServer, bool bLocal, const FString& Op = FString(), const FString& Class = TEXT("lockable"), const FString& Who = FString())
	{
		Facts.Add(TEXT("managed"), {FValue::Symbol(P)});
		Facts.Add(TEXT("state"), {FValue::Symbol(P), FValue::Symbol(Class), FValue::Symbol(Who)});
		if (bServer) Facts.Add(TEXT("on_server"), {FValue::Symbol(P)});
		if (bLocal) Facts.Add(TEXT("local"), {FValue::Symbol(P)});
		if (!Op.IsEmpty()) Facts.Add(TEXT("change"), {FValue::Symbol(P), FValue::Symbol(Op)});
	}
	void Fact(const TCHAR* Rel, const FString& A) { Facts.Add(Rel, {FValue::Symbol(A)}); }
	void Fact(const TCHAR* Rel, const FString& A, const FString& B) { Facts.Add(Rel, {FValue::Symbol(A), FValue::Symbol(B)}); }
};

struct FJudged
{
	bool bRan = false;
	FString Verdict;
	TSet<FString> Conflicts, Warnings, Breaks; // kind:package:other; a:b
};

FJudged Judge(const FWorld& World)
{
	FJudged Out;
	McpDatalog::FEngine Rules;
	FString Error;
	Out.bRan = McpRuleSets::Run(TEXT("submit"), World.Facts, Rules, Error);
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("verdict"))) Out.Verdict = Row[0].Text;
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("conflict"))) Out.Conflicts.Add(Row[0].Text + TEXT(":") + Row[1].Text + TEXT(":") + Row[2].Text);
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("warning"))) Out.Warnings.Add(Row[0].Text + TEXT(":") + Row[1].Text + TEXT(":") + Row[2].Text);
	for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("new_break"))) Out.Breaks.Add(Row[0].Text + TEXT(":") + Row[1].Text);
	return Out;
}
} // namespace McpPreflight::PreflightTesting

bool FMcpPreflightTest::RunTest(const FString& Parameters)
{
	using McpPreflight::PreflightTesting::FJudged;
	using McpPreflight::PreflightTesting::FWorld;
	using McpPreflight::PreflightTesting::Judge;
	auto Expect = [this](const TCHAR* Label, const FWorld& World, const TCHAR* Verdict, const TArray<FString>& Conflicts, const TArray<FString>& Warnings = {}) {
		const FJudged J = Judge(World);
		TestTrue(FString::Printf(TEXT("%s: rules ran"), Label), J.bRan);
		TestEqual(FString::Printf(TEXT("%s: verdict"), Label), J.Verdict, FString(Verdict));
		TestEqual(FString::Printf(TEXT("%s: conflicts %s"), Label, *FString::Join(J.Conflicts.Array(), TEXT(" "))), J.Conflicts.Num(), Conflicts.Num());
		for (const FString& C : Conflicts) TestTrue(FString::Printf(TEXT("%s: %s predicted"), Label, *C), J.Conflicts.Contains(C));
		for (const FString& W : Warnings) TestTrue(FString::Printf(TEXT("%s: warns %s (%s)"), Label, *W, *FString::Join(J.Warnings.Array(), TEXT(" "))), J.Warnings.Contains(W));
	};
	const FString M = TEXT("/Game/M_Rock"), T = TEXT("/Game/T_Rock"), MI = TEXT("/Game/MI_Rock"), N = TEXT("/Game/M_Stone");
	{
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("locked_by_other"), TEXT("dana"));
		Expect(TEXT("held by another"), W, TEXT("blocked"), {TEXT("locked_by_other:/Game/M_Rock:")});
	}
	{
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("not_at_head")); W.Fact(TEXT("differs"), M);
		Expect(TEXT("behind the server"), W, TEXT("blocked"), {TEXT("not_at_head:/Game/M_Rock:")});
	}
	for (const bool bWhole : {false, true})
	{
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("held")); W.Pkg(T, false, true, bWhole ? TEXT("add") : TEXT(""), bWhole ? TEXT("held") : TEXT("new"));
		W.Fact(TEXT("dep"), M, T), W.Fact(TEXT("differs"), M), W.Fact(TEXT("modified"), M);
		Expect(bWhole ? TEXT("new texture added with it") : TEXT("new texture left out"), W, bWhole ? TEXT("clean") : TEXT("blocked"), bWhole ? TArray<FString>{} : TArray<FString>{TEXT("missing_dependency:/Game/M_Rock:/Game/T_Rock")});
	}
	for (const bool bWithReferencer : {false, true})
	{
		// a delete the server's head still refers to; with the referencer's fix in the change, whole
		FWorld W; W.Pkg(M, true, false, TEXT("delete"), TEXT("held")); W.Pkg(MI, true, true, bWithReferencer ? TEXT("edit") : TEXT(""), bWithReferencer ? TEXT("held") : TEXT("lockable"));
		W.Fact(TEXT("differs"), M), W.Fact(TEXT("differs"), MI), W.Fact(TEXT("modified"), MI), W.Fact(TEXT("head_dep"), MI, M), W.Pkg(N, false, true, TEXT("add"), TEXT("held")), W.Fact(TEXT("dep"), MI, N);
		Expect(bWithReferencer ? TEXT("rename with its fixed referencer") : TEXT("rename, fixed referencer left out"), W, bWithReferencer ? TEXT("clean") : TEXT("blocked"),
			bWithReferencer ? TArray<FString>{} : TArray<FString>{TEXT("deleted_while_referenced:/Game/MI_Rock:/Game/M_Rock")}, bWithReferencer ? TArray<FString>{} : TArray<FString>{TEXT("fix_left_out:/Game/MI_Rock:/Game/M_Rock")});
	}
	{
		// a rename that leaves a redirector: nothing deleted, the referencer untouched
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("held")); W.Pkg(N, false, true, TEXT("add"), TEXT("held")); W.Pkg(MI, true, true);
		W.Fact(TEXT("dep"), M, N), W.Fact(TEXT("dep"), MI, M), W.Fact(TEXT("differs"), M), W.Fact(TEXT("head_dep"), M, T), W.Pkg(T, true, true);
		Expect(TEXT("rename leaving a redirector"), W, TEXT("clean"), {});
	}
	{
		// another user changed the referencer on the server to use the asset this change deletes
		FWorld W; W.Pkg(M, true, false, TEXT("delete"), TEXT("held")); W.Pkg(MI, true, true, TEXT(""), TEXT("not_at_head")); W.Fact(TEXT("differs"), M), W.Fact(TEXT("differs"), MI), W.Fact(TEXT("head_dep"), MI, M);
		Expect(TEXT("delete against a newer referencer"), W, TEXT("blocked"), {TEXT("deleted_while_referenced:/Game/MI_Rock:/Game/M_Rock")});
	}
	{
		FWorld W; W.Pkg(M, true, false, TEXT("delete"), TEXT("held")); W.Pkg(MI, true, true, TEXT("edit"), TEXT("held")); W.Fact(TEXT("dep"), MI, M), W.Fact(TEXT("differs"), M), W.Fact(TEXT("differs"), MI), W.Fact(TEXT("head_dep"), MI, M);
		Expect(TEXT("submitted still referring to the deleted"), W, TEXT("blocked"), {TEXT("submits_reference_to_deleted:/Game/MI_Rock:/Game/M_Rock")});
	}
	const FString Map = TEXT("/Game/Maps/Dock"), Actor = TEXT("/Game/__ExternalActors__/Maps/Dock/A/B1/C2D3"), Other = TEXT("/Game/__ExternalActors__/Maps/Dock/0/F9/77AA");
	for (const bool bMapIn : {false, true})
	{
		FWorld W; W.Pkg(Map, false, true, bMapIn ? TEXT("add") : TEXT(""), bMapIn ? TEXT("held") : TEXT("new")); W.Pkg(Actor, false, true, TEXT("add"), TEXT("held")); W.Fact(TEXT("actor_of"), Actor, Map);
		Expect(bMapIn ? TEXT("a new map with its actor") : TEXT("an actor of a new map, map left out"), W, bMapIn ? TEXT("clean") : TEXT("blocked"), bMapIn ? TArray<FString>{} : TArray<FString>{FString::Printf(TEXT("map_left_out:%s:%s"), *Actor, *Map)});
	}
	{
		// one file per actor: another holds the map and another actor; this change is one actor's own file
		FWorld W; W.Pkg(Map, true, true, TEXT(""), TEXT("locked_by_other"), TEXT("dana")); W.Pkg(Other, true, true, TEXT(""), TEXT("locked_by_other"), TEXT("dana"));
		W.Pkg(Actor, true, true, TEXT("edit"), TEXT("held")); W.Fact(TEXT("actor_of"), Actor, Map), W.Fact(TEXT("actor_of"), Other, Map), W.Fact(TEXT("differs"), Actor), W.Fact(TEXT("head_dep"), Actor, Map), W.Fact(TEXT("dep"), Actor, Map);
		Expect(TEXT("an actor's own file while another holds the map"), W, TEXT("clean"), {});
	}
	{
		// deleting an actor another user's actor points at
		FWorld W; W.Pkg(Map, true, true); W.Pkg(Actor, true, false, TEXT("delete"), TEXT("held")); W.Pkg(Other, true, true, TEXT(""), TEXT("locked_by_other"), TEXT("dana"));
		W.Fact(TEXT("actor_of"), Actor, Map), W.Fact(TEXT("actor_of"), Other, Map), W.Fact(TEXT("differs"), Actor), W.Fact(TEXT("dep"), Other, Actor);
		Expect(TEXT("deleting an actor another's actor points at"), W, TEXT("blocked"), {FString::Printf(TEXT("deleted_while_referenced:%s:%s"), *Other, *Actor)}, {FString::Printf(TEXT("affects_held:%s:"), *Other)});
	}
	{
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("held")); W.Fact(TEXT("dep"), M, T); W.Fact(TEXT("managed"), T), W.Fact(TEXT("differs"), M), W.Fact(TEXT("head_dep"), M, T);
		Expect(TEXT("a break already on the server"), W, TEXT("clean"), {});
		FWorld V; V.Pkg(M, true, true, TEXT("edit"), TEXT("held")); V.Fact(TEXT("dep"), M, T); V.Fact(TEXT("managed"), T), V.Fact(TEXT("differs"), M);
		Expect(TEXT("a reference to nothing, new"), V, TEXT("blocked"), {TEXT("broken_reference:/Game/M_Rock:/Game/T_Rock")});
	}
	{
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("held")); W.Fact(TEXT("unsaved"), M);
		Expect(TEXT("unsaved"), W, TEXT("blocked"), {TEXT("unsaved:/Game/M_Rock:")});
		FWorld V; V.Pkg(M, true, true, TEXT("edit"), TEXT("lockable"));
		Expect(TEXT("edited without the lock"), V, TEXT("clean"), {}, {TEXT("edited_unlocked:/Game/M_Rock:")});
	}
	{
		// a file the provider gave no state for: nothing blocks, not clean
		FWorld W; W.Pkg(M, true, true, TEXT("edit"), TEXT("held")); W.Pkg(T, true, true, TEXT(""), TEXT("unknown"));
		Expect(TEXT("a file the provider did not report"), W, TEXT("unchecked"), {}, {TEXT("unreported:/Game/T_Rock:")});
		// a head the server did not give: the change's own, or another's while nothing is deleted, hides no conflict
		FWorld V; V.Pkg(M, true, true, TEXT("edit"), TEXT("held")); V.Fact(TEXT("differs"), M), V.Fact(TEXT("head_unread"), M);
		Expect(TEXT("the change's own head unread"), V, TEXT("clean"), {}, {TEXT("head_unread:/Game/M_Rock:")});
		V.Fact(TEXT("dep"), M, T), V.Fact(TEXT("managed"), T);
		Expect(TEXT("the change's own head unread, a break the server may have"), V, TEXT("blocked"), {TEXT("broken_reference:/Game/M_Rock:/Game/T_Rock")}, {TEXT("head_unread:/Game/M_Rock:")});
		FWorld U; U.Pkg(M, true, true, TEXT("edit"), TEXT("held")); U.Pkg(MI, true, true, TEXT(""), TEXT("not_at_head")); U.Fact(TEXT("differs"), MI), U.Fact(TEXT("head_unread"), MI);
		Expect(TEXT("another's head unread, nothing deleted"), U, TEXT("clean"), {}, {TEXT("head_unread:/Game/MI_Rock:")});
		// another's head unread while the change deletes: it may still refer to the deleted package
		FWorld D; D.Pkg(M, true, false, TEXT("delete"), TEXT("held")); D.Pkg(MI, true, true, TEXT(""), TEXT("not_at_head")); D.Fact(TEXT("differs"), M), D.Fact(TEXT("differs"), MI), D.Fact(TEXT("head_unread"), MI);
		Expect(TEXT("another's head unread while the change deletes"), D, TEXT("unchecked"), {}, {TEXT("head_unread:/Game/MI_Rock:")});
	}
	// random projects against an independent replay of the head before and after
	FRandomStream Random(9);
	for (int32 Round = 0; Round < 300; ++Round)
	{
		const int32 Count = Random.RandRange(2, 9);
		struct FP { bool bServer, bLocal, bDiffers; FString Op, Class; TArray<int32> Deps, Head; };
		TArray<FP> Ps;
		for (int32 K = 0; K < Count; ++K)
		{
			FP P;
			P.bServer = Random.FRand() < 0.7f, P.bLocal = Random.FRand() < 0.85f;
			const float Pick = Random.FRand();
			P.Op = P.bServer ? (Pick < 0.2f ? TEXT("delete") : Pick < 0.5f && P.bLocal ? TEXT("edit") : TEXT("")) : (P.bLocal && Pick < 0.5f ? TEXT("add") : TEXT(""));
			P.bLocal &= P.Op != TEXT("delete");
			P.bDiffers = P.bServer && (P.Op != TEXT("") || Random.FRand() < 0.3f);
			P.Class = Random.FRand() < 0.1f ? TEXT("locked_by_other") : TEXT("held");
			Ps.Add(P);
		}
		for (int32 K = 0; K < Count; ++K)
		{
			for (int32 J = 0; J < Count; ++J)
			{
				if (J != K && Ps[K].bLocal && Random.FRand() < 0.3f) Ps[K].Deps.Add(J);
				if (J != K && Ps[K].bDiffers && Random.FRand() < 0.3f) Ps[K].Head.Add(J);
			}
		}
		auto Name = [](int32 K) { return FString::Printf(TEXT("/Game/P%d"), K); };
		FWorld W;
		for (int32 K = 0; K < Count; ++K)
		{
			const FP& P = Ps[K];
			W.Pkg(Name(K), P.bServer, P.bLocal, P.Op, P.Class);
			if (P.bDiffers) W.Fact(TEXT("differs"), Name(K));
			for (const int32 J : P.Deps) W.Fact(TEXT("dep"), Name(K), Name(J));
			for (const int32 J : P.Head) W.Fact(TEXT("head_dep"), Name(K), Name(J));
		}
		auto HeadOf = [&](int32 K) { return Ps[K].bDiffers ? Ps[K].Head : Ps[K].bServer ? Ps[K].Deps : TArray<int32>{}; };
		auto After = [&](int32 K) { return Ps[K].Op == TEXT("add") || Ps[K].Op == TEXT("edit") || (Ps[K].bServer && Ps[K].Op != TEXT("delete")); };
		TSet<FString> Expected;
		bool bHeld = false;
		for (int32 K = 0; K < Count; ++K)
		{
			bHeld |= !Ps[K].Op.IsEmpty() && Ps[K].Class == TEXT("locked_by_other");
			const TArray<int32> AfterDeps = Ps[K].Op == TEXT("add") || Ps[K].Op == TEXT("edit") ? Ps[K].Deps : After(K) ? HeadOf(K) : TArray<int32>{};
			for (const int32 J : AfterDeps)
			{
				const bool bBefore = Ps[K].bServer && HeadOf(K).Contains(J) && !Ps[J].bServer;
				if (After(K) && !After(J) && !bBefore) Expected.Add(Name(K) + TEXT(":") + Name(J));
			}
		}
		const FJudged J = Judge(W);
		TestTrue(FString::Printf(TEXT("random %d: breaks %s vs replay %s"), Round, *FString::Join(J.Breaks.Array(), TEXT(" ")), *FString::Join(Expected.Array(), TEXT(" "))),
			J.Breaks.Num() == Expected.Num() && J.Breaks.Includes(Expected));
		TestEqual(FString::Printf(TEXT("random %d: verdict"), Round), J.Verdict, FString(Expected.Num() > 0 || bHeld ? TEXT("blocked") : TEXT("clean")));
	}
	// the map of a one-file-per-actor package
	const TSet<FString> Known{Map, TEXT("/Game/Maps")};
	TestEqual(TEXT("an actor's map"), McpPreflight::MapOfExternal(Actor, [&Known](const FString& P) { return Known.Contains(P); }), Map);
	TestEqual(TEXT("an external object's map"), McpPreflight::MapOfExternal(TEXT("/Game/__ExternalObjects__/Maps/Dock/9/AB/X"), [&Known](const FString& P) { return Known.Contains(P); }), Map);
	TestEqual(TEXT("not external"), McpPreflight::MapOfExternal(M, [](const FString&) { return true; }), FString());
	// an actor's own file is judged as its map: under the map's root, never under another's
	const TArray<FString> MapsRoot{TEXT("/Game/Maps")};
	TestEqual(TEXT("an actor's file judged as its map"), McpPreflight::JudgedAs(Actor), Map);
	TestTrue(TEXT("an actor's file under its map's root"), McpPreflight::UnderRoots(Actor, MapsRoot));
	TestTrue(TEXT("an external object's file under its map's root"), McpPreflight::UnderRoots(TEXT("/Game/__ExternalObjects__/Maps/Dock/9/AB/X"), MapsRoot));
	TestFalse(TEXT("another map's actor not under it"), McpPreflight::UnderRoots(TEXT("/Game/__ExternalActors__/Other/Dock/A/B1/C2D3"), MapsRoot));
	TestTrue(TEXT("a package under its root"), McpPreflight::UnderRoots(TEXT("/Game/Maps/Dock"), MapsRoot) && !McpPreflight::UnderRoots(M, MapsRoot));
	// a root's folders: its own, and its mirrors whether or not they are on disk, unless a root holds them already
	const FString Root = TEXT("/Game/PreflightRootTest_NeverOnDisk");
	const auto FolderOf = [](const FString& Path) { return FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(Path + TEXT("/"))); };
	const TArray<FString> Folders = McpPreflight::RootFolders({Root});
	TestTrue(FString::Printf(TEXT("root folders: the root's and both mirrors, none on disk (%s)"), *FString::Join(Folders, TEXT(" "))),
		Folders.Num() == 3 && Folders.Contains(FolderOf(Root)) && Folders.Contains(FolderOf(TEXT("/Game/__ExternalActors__/PreflightRootTest_NeverOnDisk")))
			&& Folders.Contains(FolderOf(TEXT("/Game/__ExternalObjects__/PreflightRootTest_NeverOnDisk"))));
	// the status pass tells a folder by its ending separator (Perforce reads one gone from disk through its client view)
	TestFalse(TEXT("root folders: each ends in a separator"), Folders.ContainsByPredicate([](const FString& Dir) { return !Dir.EndsWith(TEXT("/")); }));
	TestEqual(TEXT("root folders: mirrors /Game holds already"), McpPreflight::RootFolders({TEXT("/Game"), Root}).Num(), 2);
	TestEqual(TEXT("root folders: a mount root"), McpPreflight::RootFolders({TEXT("/Game")}).Num(), 1);
	TestEqual(TEXT("root folders: a root inside a mirror has none"), McpPreflight::RootFolders({TEXT("/Game/__ExternalActors__/Maps/Dock")}).Num(), 1);
	// what each provider does, as its source does it
	const McpPreflight::FProviderTraits Git = McpPreflight::TraitsOf(TEXT("Git")), Svn = McpPreflight::TraitsOf(TEXT("Subversion"));
	const McpPreflight::FProviderTraits P4 = McpPreflight::TraitsOf(TEXT("Perforce")), Plastic = McpPreflight::TraitsOf(TEXT("Plastic SCM"));
	TestTrue(TEXT("providers: Git fetches as Synchronous, stamps no state, reports nothing in a folder gone from disk"),
		Git.FetchConcurrency == EConcurrency::Synchronous && !Git.bStampsStates && !Git.bStatusesGoneFolders);
	TestTrue(TEXT("providers: Subversion and Perforce status a folder gone from disk and stamp their states"),
		Svn.bStatusesGoneFolders && P4.bStatusesGoneFolders && Svn.bStampsStates && P4.bStampsStates);
	TestTrue(TEXT("providers: the others fetch as Asynchronous off the game thread"),
		Svn.FetchConcurrency == EConcurrency::Asynchronous && P4.FetchConcurrency == EConcurrency::Asynchronous && Plastic.FetchConcurrency == EConcurrency::Asynchronous && !Plastic.bStatusesGoneFolders);
	// a file gone from disk: in the change while reported in this call and still held, else a stale entry
	const FDateTime Asked = FDateTime(2026, 12, 1, 10, 0, 0), Now = Asked + FTimespan::FromSeconds(2.0), Before = Asked - FTimespan::FromHours(1.0);
	McpLocks::FState Deleted;
	Deleted.bKnown = true, Deleted.bControlled = true, Deleted.bDeleted = true, Deleted.bOnDisk = false;
	McpLocks::FState Gone;
	Gone.bKnown = true, Gone.bOnDisk = false;
	TestTrue(TEXT("gone: an svn delete reported now counts"), McpPreflight::GoneFileCounts(Deleted, Now, Asked, true));
	TestFalse(TEXT("gone: an svn delete not reported since the call began (committed) is stale"), McpPreflight::GoneFileCounts(Deleted, Before, Asked, true));
	TestFalse(TEXT("gone: a file deleted at head and here, reported now, is in no change"), McpPreflight::GoneFileCounts(Gone, Now, Asked, true));
	TestTrue(TEXT("gone: a git rm, its state never stamped, counts"), McpPreflight::GoneFileCounts(Deleted, FDateTime(0), Asked, false));
	TestFalse(TEXT("gone: a git rm committed since (asked by name: not controlled) is stale"), McpPreflight::GoneFileCounts(Gone, FDateTime(0), Asked, false));
	return true;
}
#endif
