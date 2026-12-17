// Copyright (c) 2025 EngineWire Contributors
//
// The head revisions a preflight needs, judged through Facts and rule set submit.dl (McpPreflight.h).
//   Unread: a teammate's newer M_Crate (behind here, not in the change) whose head was not read while the change
//   deletes T_Old is unchecked with head_unread, never clean; read, it is blocked by deleted_while_referenced. A head
//   unread is warned with its reason wherever it lies under the roots, and blocked still wins over unchecked.
//   Needed: a file the change deletes needs no head, and with nothing to submit no head matters. On 300 random projects,
//   each judged with a random part of its needed heads unread and again with all of them read: every unread one is
//   warned; the verdict is unchecked exactly when nothing blocks and one outside the change is unread while the change
//   deletes a package; otherwise every conflict of the full reading is found and any other is on a file of the change
//   whose head was unread, so clean is never wrong. A deleted file's head facts change no conflict, warning, blast
//   radius or verdict.
//   Plan: HeadsToFetch takes first the heads that can change the verdict (the files outside the change while it deletes
//   a package, else the change's own), gives each head past the cap its reason, and MarkUnfetched gives the rest the
//   budget's; without a delete, unread heads leave the verdict clean and are warned.
//   Caller: KeepPermitted leaves a caller held to /Game/TeamA its own packages only, with no reference to another's,
//   so another team's held file, unsubmitted texture and held actor file neither block nor show; the caller's own
//   map's actor file (under /Game/__ExternalActors__/TeamA) is its own and stays.

#include "Preflight/McpPreflight.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Foundation/Datalog/McpRuleSets.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreflightHeadsTest, "EngineWire.Infra.PreflightHeads", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPreflight::PreflightHeadsTesting
{
FPackage Pkg(const FString& Name, bool bServer, bool bLocal, const FString& Op, const FString& Class)
{
	FPackage P;
	P.Package = Name, P.File.Class = Class, P.Op = Op;
	P.bOnServer = bServer, P.bLocal = bLocal;
	return P;
}

struct FJudgedHeads
{
	bool bRan = false;
	FString Verdict;
	TSet<FString> Conflicts, Warnings, Blast; // kind:package:other; package
};

FJudgedHeads JudgeHeads(const FRead& Read)
{
	FJudgedHeads Out;
	McpDatalog::FEngine Rules;
	FString Error;
	Out.bRan = McpRuleSets::Run(TEXT("submit"), Facts(Read), Rules, Error);
	for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("verdict"))) Out.Verdict = Row[0].Text;
	for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("conflict"))) Out.Conflicts.Add(Row[0].Text + TEXT(":") + Row[1].Text + TEXT(":") + Row[2].Text);
	for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("warning"))) Out.Warnings.Add(Row[0].Text + TEXT(":") + Row[1].Text + TEXT(":") + Row[2].Text);
	for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("blast"))) Out.Blast.Add(Row[0].Text);
	return Out;
}

// /Game/Props: T_Old deleted by this change; M_Crate behind here (a teammate's newer revision), its copy here using
// T_New; its head read (referring to T_Old) or not.
FRead CrateProject(bool bHeadRead)
{
	FRead Read;
	Read.Roots = {TEXT("/Game/Props")};
	Read.Packages.Add(Pkg(TEXT("/Game/Props/T_Old"), true, false, TEXT("delete"), TEXT("held")));
	Read.Packages.Last().bDiffers = true;
	Read.Packages.Add(Pkg(TEXT("/Game/Props/T_New"), true, true, TEXT(""), TEXT("lockable")));
	FPackage Crate = Pkg(TEXT("/Game/Props/M_Crate"), true, true, TEXT(""), TEXT("not_at_head"));
	Crate.bDiffers = true;
	Crate.Deps = {TEXT("/Game/Props/T_New")};
	Crate.bHeadRead = bHeadRead;
	Crate.HeadDeps = bHeadRead ? TArray<FString>{TEXT("/Game/Props/T_Old")} : TArray<FString>{};
	Crate.HeadWhy = bHeadRead ? FString() : TEXT("it is behind the server, and no svn command line was found to read the head with");
	Read.Packages.Add(Crate);
	return Read;
}
} // namespace McpPreflight::PreflightHeadsTesting

bool FMcpPreflightHeadsTest::RunTest(const FString& Parameters)
{
	using namespace McpPreflight;
	using namespace McpPreflight::PreflightHeadsTesting;
	const FString Unread = TEXT("head_unread:/Game/Props/M_Crate:");
	{
		const FJudgedHeads J = JudgeHeads(CrateProject(false));
		TestTrue(TEXT("unread: rules ran"), J.bRan);
		TestEqual(TEXT("a teammate's newer M_Crate unread while T_Old is deleted: unchecked, never clean"), J.Verdict, FString(TEXT("unchecked")));
		TestTrue(FString::Printf(TEXT("its head warned unread (%s)"), *FString::Join(J.Warnings.Array(), TEXT(" "))), J.Warnings.Contains(Unread));
		TestEqual(TEXT("nothing known to block"), J.Conflicts.Num(), 0);
		const FJudgedHeads R = JudgeHeads(CrateProject(true));
		TestEqual(TEXT("read, its head blocks the delete"), R.Verdict, FString(TEXT("blocked")));
		TestTrue(TEXT("deleted while M_Crate's head refers to it"), R.Conflicts.Contains(TEXT("deleted_while_referenced:/Game/Props/M_Crate:/Game/Props/T_Old")));
		TestFalse(TEXT("read: no unread warning"), R.Warnings.Contains(Unread));
		FRead Both = CrateProject(false);
		Both.Packages.Add(Pkg(TEXT("/Game/Props/M_Held"), true, true, TEXT("edit"), TEXT("locked_by_other")));
		const FJudgedHeads B = JudgeHeads(Both);
		TestEqual(TEXT("a conflict as well: blocked wins"), B.Verdict, FString(TEXT("blocked")));
		TestTrue(TEXT("and the unread head is still warned"), B.Warnings.Contains(Unread));
	}
	{
		// a deleted file's head is not needed; with nothing to submit, no head is
		FRead Read = CrateProject(true);
		Read.Packages[0].HeadWhy = TEXT("revision 7 could not be fetched");
		TestFalse(TEXT("a file the change deletes needs no head"), Read.Packages[0].NeedsHead());
		TestFalse(TEXT("so it is never unread"), JudgeHeads(Read).Warnings.Contains(TEXT("head_unread:/Game/Props/T_Old:")));
		FRead Idle = CrateProject(false);
		Idle.Packages.RemoveAt(0);
		Idle.Packages.Last().HeadWhy.Reset();
		TestEqual(TEXT("nothing to submit: clean though a head is unread"), JudgeHeads(Idle).Verdict, FString(TEXT("clean")));
		TestEqual(TEXT("nothing to submit: no head fetched"), HeadsToFetch(Idle, MaxHeads).Num(), 0);
		TestTrue(TEXT("nothing to submit: none given a reason"), Idle.Packages.Last().HeadWhy.IsEmpty());
	}
	{
		// the plan, while the change deletes C_Gone: B_Other's head first (it may still refer to C_Gone), the cap, then the budget
		FRead Read;
		Read.Roots = {TEXT("/Game")};
		for (const TCHAR* Name : {TEXT("/Game/B_Other"), TEXT("/Game/A_Edit"), TEXT("/Game/C_Gone"), TEXT("/Game/D_Same")})
		{
			FPackage P = Pkg(Name, true, true, TEXT(""), TEXT("held"));
			P.bDiffers = FString(Name) != TEXT("/Game/D_Same");
			P.Op = FString(Name) == TEXT("/Game/A_Edit") ? TEXT("edit") : FString(Name) == TEXT("/Game/C_Gone") ? TEXT("delete") : TEXT("");
			Read.Packages.Add(P);
		}
		FRead NoDelete = Read;
		const TArray<int32> Order = HeadsToFetch(Read, 1);
		TestTrue(TEXT("plan: the file outside the change first while it deletes, within the cap"), Order.Num() == 1 && Order[0] == 0);
		TestEqual(TEXT("plan: past the cap, its reason"), Read.Packages[1].HeadWhy, FString(TEXT("past the 1 head revisions one call fetches")));
		TestTrue(TEXT("plan: the deleted and the unchanged need none"), Read.Packages[2].HeadWhy.IsEmpty() && Read.Packages[3].HeadWhy.IsEmpty());
		MarkUnfetched(Read, TEXT("not fetched within budget (budgetSeconds 0)"));
		TestEqual(TEXT("plan: the budget's reason for the one not reached"), Read.Packages[0].HeadWhy, FString(TEXT("not fetched within budget (budgetSeconds 0)")));
		TestEqual(TEXT("plan: the cap's reason kept"), Read.Packages[1].HeadWhy, FString(TEXT("past the 1 head revisions one call fetches")));
		const FJudgedHeads J = JudgeHeads(Read);
		TestEqual(TEXT("plan: B_Other unread while C_Gone is deleted: unchecked"), J.Verdict, FString(TEXT("unchecked")));
		TestTrue(TEXT("plan: both unread warned, the deleted not"), J.Warnings.Contains(TEXT("head_unread:/Game/A_Edit:")) && J.Warnings.Contains(TEXT("head_unread:/Game/B_Other:")) && !J.Warnings.Contains(TEXT("head_unread:/Game/C_Gone:")));
		// without the delete: the change's own head first, and no unread head can hide a conflict
		NoDelete.Packages.RemoveAt(2);
		const TArray<int32> Own = HeadsToFetch(NoDelete, 1);
		TestTrue(TEXT("plan without a delete: the change's file first"), Own.Num() == 1 && Own[0] == 1);
		TestEqual(TEXT("plan without a delete: the other past the cap"), NoDelete.Packages[0].HeadWhy, FString(TEXT("past the 1 head revisions one call fetches")));
		MarkUnfetched(NoDelete, TEXT("not fetched within budget (budgetSeconds 0)"));
		const FJudgedHeads N = JudgeHeads(NoDelete);
		TestEqual(TEXT("plan without a delete: clean, though both are unread"), N.Verdict, FString(TEXT("clean")));
		TestTrue(TEXT("plan without a delete: both still warned"), N.Warnings.Contains(TEXT("head_unread:/Game/A_Edit:")) && N.Warnings.Contains(TEXT("head_unread:/Game/B_Other:")));
	}
	{
		// a caller held to /Game/TeamA: another team's held file and its unsubmitted texture neither block nor show
		FRead Read;
		Read.Roots = {TEXT("/Game")};
		FPackage Mine = Pkg(TEXT("/Game/TeamA/M_Wall"), true, true, TEXT("edit"), TEXT("held"));
		Mine.Deps = {TEXT("/Game/TeamA/T_Wall"), TEXT("/Game/TeamB/T_Secret")};
		Mine.HeadDeps = {TEXT("/Game/TeamA/T_Wall"), TEXT("/Game/TeamB/T_Old")};
		Mine.bDiffers = true;
		Mine.bHeadRead = true;
		Read.Packages.Add(Mine);
		Read.Packages.Add(Pkg(TEXT("/Game/TeamA/T_Wall"), true, true, TEXT(""), TEXT("lockable")));
		Read.Packages.Add(Pkg(TEXT("/Game/TeamB/M_Door"), true, true, TEXT("edit"), TEXT("locked_by_other")));
		Read.Packages.Add(Pkg(TEXT("/Game/TeamB/T_Secret"), false, true, TEXT(""), TEXT("new")));
		// each team's World Partition map keeps its actors in files of their own, outside the team's folder
		const FString MyActor = TEXT("/Game/__ExternalActors__/TeamA/Maps/Arena/A/B1/C2D3"), TheirActor = TEXT("/Game/__ExternalActors__/TeamB/Maps/Dock/0/F9/77AA");
		Read.Packages.Add(Pkg(MyActor, true, true, TEXT("edit"), TEXT("held")));
		Read.Packages.Last().Map = TEXT("/Game/TeamA/Maps/Arena");
		Read.Packages.Add(Pkg(TheirActor, true, true, TEXT("edit"), TEXT("locked_by_other")));
		Read.Unchanged = {TEXT("/Game/TeamB/M_Door")};
		TestEqual(TEXT("caller: all of it blocks"), JudgeHeads(Read).Verdict, FString(TEXT("blocked")));
		KeepPermitted(Read, [](const FString& Path) { return Path.StartsWith(TEXT("/Game/TeamA/")); });
		const FJudgedHeads J = JudgeHeads(Read);
		TestEqual(TEXT("caller: its own packages only, its map's actor file with them"), Read.Packages.Num(), 3);
		TestTrue(TEXT("caller: its own actor's file kept, with its map"), Read.Packages.ContainsByPredicate([&MyActor](const FPackage& P) { return P.Package == MyActor && !P.Map.IsEmpty(); }));
		TestEqual(TEXT("caller: no other's name left"), Read.Unchanged.Num() + Read.Packages[0].Deps.Num() + Read.Packages[0].HeadDeps.Num(), 2);
		TestEqual(TEXT("caller: clean"), J.Verdict, FString(TEXT("clean")));
		const FString All = FString::Join(J.Conflicts.Array(), TEXT(" ")) + FString::Join(J.Warnings.Array(), TEXT(" ")) + FString::Join(J.Blast.Array(), TEXT(" "));
		TestFalse(FString::Printf(TEXT("caller: nothing of TeamB judged (%s)"), *All), All.Contains(TEXT("TeamB")));
	}
	// random projects, judged with a random part of the needed heads unread and with every head read
	FRandomStream Random(17);
	for (int32 Round = 0; Round < 300; ++Round)
	{
		const int32 Count = Random.RandRange(2, 8);
		auto Name = [](int32 K) { return FString::Printf(TEXT("/Game/P%d"), K); };
		FRead Full;
		Full.Roots = {TEXT("/Game")};
		for (int32 K = 0; K < Count; ++K)
		{
			const bool bServer = Random.FRand() < 0.7f;
			const float Pick = Random.FRand();
			const FString Op = bServer ? (Pick < 0.25f ? TEXT("delete") : Pick < 0.5f ? TEXT("edit") : TEXT("")) : (Pick < 0.5f ? TEXT("add") : TEXT(""));
			FPackage P = Pkg(Name(K), bServer, Op != TEXT("delete"), Op, Random.FRand() < 0.1f ? TEXT("locked_by_other") : TEXT("held"));
			P.bDiffers = bServer && (!Op.IsEmpty() || Random.FRand() < 0.4f);
			P.bHeadRead = P.bDiffers;
			Full.Packages.Add(P);
		}
		for (FPackage& P : Full.Packages)
		{
			for (int32 J = 0; J < Count; ++J)
			{
				if (Name(J) != P.Package && P.bLocal && Random.FRand() < 0.3f) P.Deps.Add(Name(J));
				if (Name(J) != P.Package && P.bDiffers && Random.FRand() < 0.3f) P.HeadDeps.Add(Name(J));
			}
		}
		const bool bChanging = Full.Packages.ContainsByPredicate([](const FPackage& P) { return !P.Op.IsEmpty(); });
		const bool bDeletes = Full.Packages.ContainsByPredicate([](const FPackage& P) { return P.Op == TEXT("delete"); });
		FRead Read = Full;
		bool bHides = false;
		TSet<FString> UnreadInChange;
		for (FPackage& P : Read.Packages)
		{
			if (P.NeedsHead() && Random.FRand() < 0.4f)
			{
				P.bHeadRead = false;
				P.HeadDeps.Reset();
				bHides |= bDeletes && P.Op.IsEmpty();
				if (!P.Op.IsEmpty()) UnreadInChange.Add(P.Package);
			}
		}
		const FJudgedHeads Truth = JudgeHeads(Full), J = JudgeHeads(Read);
		for (const FPackage& P : Read.Packages)
		{
			const bool bNeeded = bChanging && P.NeedsHead() && !P.bHeadRead;
			TestTrue(FString::Printf(TEXT("random %d: %s warned unread exactly when needed and unread"), Round, *P.Package), J.Warnings.Contains(TEXT("head_unread:") + P.Package + TEXT(":")) == bNeeded);
		}
		const FString Expected = J.Conflicts.Num() > 0 ? TEXT("blocked") : bHides ? TEXT("unchecked") : TEXT("clean");
		TestEqual(*FString::Printf(TEXT("random %d: unchecked exactly when an unread head can hide a conflict"), Round), J.Verdict, Expected);
		TestTrue(FString::Printf(TEXT("random %d: clean only when clean with every head read (%s)"), Round, *Truth.Verdict), J.Verdict != TEXT("clean") || Truth.Verdict == TEXT("clean"));
		if (!bHides)
		{
			TestTrue(FString::Printf(TEXT("random %d: every conflict of the full reading found"), Round), J.Conflicts.Includes(Truth.Conflicts));
			for (const FString& Extra : J.Conflicts.Difference(Truth.Conflicts))
			{
				TArray<FString> Parts;
				Extra.ParseIntoArray(Parts, TEXT(":"));
				TestTrue(FString::Printf(TEXT("random %d: %s is on a file of the change whose head was unread"), Round, *Extra), Parts.Num() > 1 && UnreadInChange.Contains(Parts[1]));
			}
		}
		FRead Without = Read;
		for (FPackage& P : Without.Packages)
		{
			if (P.Op == TEXT("delete"))
			{
				P.HeadDeps.Reset();
				P.bHeadRead = !P.bHeadRead;
			}
		}
		const FJudgedHeads W = JudgeHeads(Without);
		TestTrue(FString::Printf(TEXT("random %d: a deleted file's head changes nothing"), Round),
			W.Verdict == J.Verdict && W.Conflicts.Num() == J.Conflicts.Num() && W.Conflicts.Includes(J.Conflicts) && W.Warnings.Num() == J.Warnings.Num() && W.Warnings.Includes(J.Warnings)
				&& W.Blast.Num() == J.Blast.Num() && W.Blast.Includes(J.Blast));
	}
	return true;
}
#endif
