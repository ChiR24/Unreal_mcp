// Copyright (c) 2025 EngineWire Contributors

#include "Build/McpBuild.h"
#include "Locks/McpLocks.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocksTest, "EngineWire.Infra.Locks.KnownAnswers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBuildDistributionTest, "EngineWire.Infra.BuildDistribution", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
McpLocks::FFile McpLkTestFile(const TCHAR* Name, TFunctionRef<void(McpLocks::FState&)> Set)
{
	McpLocks::FFile File;
	File.File = Name;
	File.State.bKnown = true;
	File.State.bControlled = true;
	Set(File.State);
	FString Detail;
	File.Class = McpLocks::Classify(File.State, Detail);
	return File;
}

bool McpBdTestHas(const TSharedPtr<FJsonObject>& Result, const TCHAR* Field, const TCHAR* Check)
{
	for (const TSharedPtr<FJsonValue>& Each : Result->GetArrayField(Field))
	{
		if (Each->AsObject()->GetStringField(TEXT("check")) == Check)
		{
			return true;
		}
	}
	return false;
}
} // namespace

bool FMcpLocksTest::RunTest(const FString& Parameters)
{
	using McpLocks::FFile;
	using McpLocks::FState;
	const FFile Lockable = McpLkTestFile(TEXT("A"), [](FState& S) { S.bCanCheckout = true; });
	const FFile Other = McpLkTestFile(TEXT("B"), [](FState& S) { S.bCheckedOutOther = true; S.Who = TEXT("dana"); S.bCanCheckout = true; });
	const FFile Stale = McpLkTestFile(TEXT("C"), [](FState& S) { S.bCurrent = false; S.bCanCheckout = true; });
	const FFile Held = McpLkTestFile(TEXT("D"), [](FState& S) { S.bCheckedOut = true; });
	const FFile HeldChanged = McpLkTestFile(TEXT("E"), [](FState& S) { S.bCheckedOut = true; S.bModified = true; });
	const FFile Fresh = McpLkTestFile(TEXT("F"), [](FState& S) { S.bControlled = false; S.bOnDisk = false; });
	const FFile Git = McpLkTestFile(TEXT("G"), [](FState&) {});
	const FFile Branch = McpLkTestFile(TEXT("H"), [](FState& S) { S.bOtherBranch = true; S.bCanCheckout = true; });
	const FFile Conflict = McpLkTestFile(TEXT("I"), [](FState& S) { S.bConflicted = true; S.bCheckedOut = true; });
	TestEqual(TEXT("lockable"), Lockable.Class, FString(TEXT("lockable")));
	TestEqual(TEXT("another user holds it"), Other.Class, FString(TEXT("locked_by_other")));
	TestEqual(TEXT("behind the server"), Stale.Class, FString(TEXT("not_at_head")));
	TestEqual(TEXT("held"), Held.Class, FString(TEXT("held")));
	TestEqual(TEXT("not on the server"), Fresh.Class, FString(TEXT("new")));
	TestEqual(TEXT("a provider without locks"), Git.Class, FString(TEXT("unlockable")));
	TestEqual(TEXT("changed on another branch"), Branch.Class, FString(TEXT("other_branch")));
	TestEqual(TEXT("a conflict wins over held"), Conflict.Class, FString(TEXT("conflicted")));
	// Git reports every tracked file checked out: a checkout there holds nothing, and its files are unlockable
	TestFalse(TEXT("a Git checkout holds nothing"), McpLocks::CheckOutHolds(TEXT("Git")));
	TestTrue(TEXT("a Subversion lock and a Perforce checkout hold the file"), McpLocks::CheckOutHolds(TEXT("Subversion")) && McpLocks::CheckOutHolds(TEXT("Perforce")));
	FState Unknown;
	FString Detail;
	TestEqual(TEXT("unreported"), McpLocks::Classify(Unknown, Detail), FString(TEXT("unknown")));

	bool bBlocked = false;
	TestEqual(TEXT("all lockable or held: the lockable ones are taken"), McpLocks::AcquirePlan({Lockable, Held, Fresh, Lockable}, true, bBlocked), TArray<int32>({0, 3}));
	TestFalse(TEXT("and nothing blocks"), bBlocked);
	TestTrue(TEXT("one held by another: nothing is taken"), McpLocks::AcquirePlan({Lockable, Other}, true, bBlocked).IsEmpty() && bBlocked);
	McpLocks::AcquirePlan({Lockable, Git}, true, bBlocked);
	TestTrue(TEXT("a file that cannot be locked blocks when locks are required"), bBlocked);
	TestEqual(TEXT("and is let through when not"), McpLocks::AcquirePlan({Lockable, Git}, false, bBlocked), TArray<int32>({0}));
	TestFalse(TEXT("unblocked"), bBlocked);

	// Two asked; the provider gave the first only: the first is handed back, the other never taken.
    FFile Acquired = Held;
    Acquired.File = Lockable.File;
    TestTrue(TEXT("same clean file may be returned"), McpLocks::MayRevertCheckout(Lockable, Acquired));
    FFile ModifiedBefore = Lockable;
    ModifiedBefore.State.bModified = true;
    TestFalse(TEXT("local changes before checkout survive"), McpLocks::MayRevertCheckout(ModifiedBefore, Acquired));
    Acquired.State.bModified = true;
    TestFalse(TEXT("edited checkout is never reverted"), McpLocks::MayRevertCheckout(Lockable, Acquired));
    TestFalse(TEXT("different file refused"), McpLocks::MayRevertCheckout(Lockable, Held));
    TestFalse(TEXT("unknown status is never reverted"), McpLocks::MayRevertCheckout(Lockable, FFile()));
    TestEqual(TEXT("rollback of a partial acquire"), McpLocks::RollbackPlan({Lockable, Lockable}, {Held, Other}, {0, 1}), TArray<int32>({0}));
	TestTrue(TEXT("no rollback when all came out held"), McpLocks::RollbackPlan({Lockable, Lockable}, {Held, Held}, {0, 1}).IsEmpty());
	TestTrue(TEXT("a file held before the call is never handed back"), McpLocks::RollbackPlan({Held, Lockable}, {Held, Other}, {0, 1}).IsEmpty());
	TArray<int32> Kept;
	TestEqual(TEXT("release gives back unchanged held files"), McpLocks::ReleasePlan({Held, HeldChanged, Lockable}, Kept), TArray<int32>({0}));
	TestEqual(TEXT("and keeps the changed ones"), Kept, TArray<int32>({1}));

	TArray<FFile> Files{Lockable, Other, Fresh};
	const TSharedPtr<FJsonObject> Report = McpLocks::Report(Files, TEXT("Perforce"), TEXT("rename"), true);
	TestEqual(TEXT("blocked verdict"), Report->GetStringField(TEXT("verdict")), FString(TEXT("blocked")));
	TestEqual(TEXT("one blocker"), Report->GetArrayField(TEXT("blockers")).Num(), 1);
	TestTrue(TEXT("new files noted"), McpBdTestHas(Report, TEXT("notes"), TEXT("new_files")));

	TestTrue(TEXT("... spans directories"), McpLocks::PerforceMatch(TEXT("//depot/....uasset"), TEXT("//depot/Game/Maps/A.uasset"), true));
	TestFalse(TEXT("* stays in one directory"), McpLocks::PerforceMatch(TEXT("//depot/*.uasset"), TEXT("//depot/Game/A.uasset"), true));
	TestTrue(TEXT("* within one"), McpLocks::PerforceMatch(TEXT("//depot/Game/*.uasset"), TEXT("//depot/Game/A.uasset"), true));
	TestTrue(TEXT("%%1 as *"), McpLocks::PerforceMatch(TEXT("//depot/%%1/A.umap"), TEXT("//depot/Maps/A.umap"), true));
	TestFalse(TEXT("case-sensitive server"), McpLocks::PerforceMatch(TEXT("//depot/....UASSET"), TEXT("//depot/a.uasset"), true));
	TestTrue(TEXT("case-insensitive server"), McpLocks::PerforceMatch(TEXT("//depot/....UASSET"), TEXT("//depot/a.uasset"), false));
	TestFalse(TEXT("the whole path must match"), McpLocks::PerforceMatch(TEXT("//depot/....uasset"), TEXT("//depot/a.uasset.bak"), true));

	const TArray<McpLocks::FTypeMapLine> Map = McpLocks::ParseTypeMap(TEXT("... TypeMap0 binary //....uasset\n... TypeMap1 binary+l //depot/Game/....uasset\n... TypeMap2 binary+l -//depot/Game/Shared/...\n"));
	TestEqual(TEXT("three typemap lines"), Map.Num(), 3);
	TestTrue(TEXT("an exclusion line"), Map.Num() == 3 && Map[2].bExclude && Map[2].Path == TEXT("//depot/Game/Shared/..."));
	TestEqual(TEXT("the last match wins"), McpLocks::TypeMapType(Map, TEXT("//depot/Game/A.uasset"), true), FString(TEXT("binary+l")));
	TestEqual(TEXT("outside it, the earlier line"), McpLocks::TypeMapType(Map, TEXT("//other/A.uasset"), true), FString(TEXT("binary")));
	TestTrue(TEXT("an exclusion clears it"), McpLocks::TypeMapType(Map, TEXT("//depot/Game/Shared/A.uasset"), true).IsEmpty());
	TestTrue(TEXT("+l is exclusive"), McpLocks::IsExclusiveType(TEXT("binary+l")) && McpLocks::IsExclusiveType(TEXT("binary+Sl")));
	TestFalse(TEXT("ltext is a base type, not a lock"), McpLocks::IsExclusiveType(TEXT("ltext")) || McpLocks::IsExclusiveType(TEXT("binary")));
	const TArray<TMap<FString, FString>> Records = McpLocks::ParseZtag(TEXT("... depotFile //depot/A.uasset\n... headType binary+l\n\n... depotFile //depot/B.uasset\n... headType binary\n"));
	TestTrue(TEXT("two fstat records"), Records.Num() == 2 && Records[1].FindRef(TEXT("headType")) == TEXT("binary"));
	return true;
}

bool FMcpBuildDistributionTest::RunTest(const FString& Parameters)
{
	McpBuild::FFacts Facts;
	// One element per line, as the files are written (the engine's XML reader, which UnrealBuildTool's files are read
	// with here as in the engine, works line by line).
	const FString Xml = FString::Join(TArray<FString>{TEXT("<?xml version=\"1.0\" encoding=\"utf-8\" ?>"), TEXT("<Configuration xmlns=\"https://www.unrealengine.com/BuildConfiguration\">"),
		TEXT("<BuildConfiguration>"), TEXT("<bAllowUBALocalExecutor>false</bAllowUBALocalExecutor>"), TEXT("<bAllowXGE>false</bAllowXGE>"), TEXT("</BuildConfiguration>"),
		TEXT("<UnrealBuildAccelerator>"), TEXT("<bForceBuildAllRemote>true</bForceBuildAllRemote>"), TEXT("</UnrealBuildAccelerator>"),
		TEXT("<Horde>"), TEXT("<Server>https://horde.example.test</Server>"), TEXT("<Pool>Win</Pool>"), TEXT("<bDisableHorde>true</bDisableHorde>"), TEXT("</Horde>"), TEXT("</Configuration>")}, TEXT("\n"));
	TestTrue(TEXT("a configuration file"), McpBuild::ReadXml(Xml, TEXT("a.xml"), true, Facts));
	TestFalse(TEXT("not one"), McpBuild::ReadXml(TEXT("<Other/>"), TEXT("b.xml"), true, Facts));
	TestEqual(TEXT("the old executor name maps to the new"), Facts.Ubt.FindRef(TEXT("BuildConfiguration.bAllowUBAExecutor")).Value, FString(TEXT("false")));
	TestEqual(TEXT("the server the editor reads"), Facts.Horde.FindRef(TEXT("Server")).Value, FString(TEXT("https://horde.example.test")));
	TestEqual(TEXT("bDisableHorde disables"), Facts.Horde.FindRef(TEXT("Enabled")).Value, FString(TEXT("Disabled")));
	McpBuild::FFacts Project;
	McpBuild::ReadXml(Xml, TEXT("p.xml"), false, Project);
	TestFalse(TEXT("the project's file is UnrealBuildTool's only"), Project.Horde.Contains(TEXT("Server")));
	TestTrue(TEXT("but UnrealBuildTool reads it"), Project.Ubt.Contains(TEXT("Horde.Server")));
	TestTrue(TEXT("True enables"), McpBuild::EnabledValue(TEXT("True"), false));
	TestFalse(TEXT("BuildMachineOnly off a build machine"), McpBuild::EnabledValue(TEXT("BuildMachineOnly"), false));
	TestTrue(TEXT("and on one"), McpBuild::EnabledValue(TEXT("BuildMachineOnly"), true));

	TestTrue(TEXT("forcing remote with no helpers hangs"), McpBdTestHas(McpBuild::Verify(Facts), TEXT("problems"), TEXT("force_remote_without_helpers")));
	McpBuild::FFacts On;
	On.bHordeEnabled = true;
	On.Horde.Add(TEXT("Provider"), {TEXT("Uba.Provider.Horde"), TEXT("INI")});
	const TSharedPtr<FJsonObject> NoServer = McpBuild::Verify(On);
	TestTrue(TEXT("enabled with no server"), McpBdTestHas(NoServer, TEXT("problems"), TEXT("horde_without_server")));
	TestTrue(TEXT("and no UbaController plugin"), McpBdTestHas(NoServer, TEXT("problems"), TEXT("uba_controller_off")));
	On.Horde.Add(TEXT("Server"), {TEXT("http://127.0.0.1:1"), TEXT("INI")});
	On.bUbaPlugin = true;
	On.bProbed = true;
	On.ProbeError = TEXT("no connection");
	TestTrue(TEXT("a server that does not answer"), McpBdTestHas(McpBuild::Verify(On), TEXT("problems"), TEXT("horde_unreachable")));
	TestTrue(TEXT("nothing distributed is a note"), McpBdTestHas(McpBuild::Verify(McpBuild::FFacts()), TEXT("notes"), TEXT("distribution_off")));
	TestEqual(TEXT("and ok"), McpBuild::Verify(McpBuild::FFacts())->GetStringField(TEXT("verdict")), FString(TEXT("ok")));
	return true;
}
#endif
