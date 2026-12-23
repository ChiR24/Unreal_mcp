#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"

#if WITH_DEV_AUTOMATION_TESTS && !PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"
#include "Tests/ProjectFile/McpProjectFileScenarios.h"

// Another program acting on the name at each step a write, a create, a conditional replace and a removal pass: it puts a
// whole file of its own there over whatever is there, makes one only where none is, or removes what is there. After
// each run: no file the other program put there is lost (it is at the name or kept beside it), the expected file is
// gone only when this call replaced or removed it or the other program did, the reply says the call's bytes were put
// at the name only when they were there as it looked again, a refused replace says when the file is not at its name any
// more, and the writer leaves no folder of its own. An unconditional write may replace the other program's file, as any
// save does; the name then holds one of the two whole.

namespace
{
using namespace McpProjectFileTest;
enum class EAct : uint8 { RenameOver, CreateAt, Remove };
const TCHAR* const ActNames[] = {TEXT("rename-over"), TEXT("create-at"), TEXT("remove")};

struct FActed
{
	bool bDone = false, bPutTheirs = false, bTookInitial = false, bAfterLook = false;
};

void Act(const FString& Folder, EAct Kind, const char* Step, FActed& Out)
{
	const FString Name = Folder / Leaf;
	const bool bInitialThere = Holds(Name, Initial());
	Out.bAfterLook = FCStringAnsi::Strcmp(Step, "verify") == 0 || FCStringAnsi::Strcmp(Step, "cleanup") == 0 || FCStringAnsi::Strcmp(Step, "done") == 0;
	if (Kind == EAct::RenameOver) Out.bDone = Out.bPutTheirs = RenameOver(Folder, Leaf, Theirs());
	if (Kind == EAct::CreateAt) Out.bDone = Out.bPutTheirs = CreateAt(Folder, Leaf, Theirs());
	if (Kind == EAct::Remove) Out.bDone = unlink(TCHAR_TO_UTF8(*Name)) == 0;
	Out.bTookInitial = Out.bDone && bInitialThere && Kind != EAct::CreateAt;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpProjectFileRaceTest, "EngineWire.Foundation.ProjectFile.Races",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpProjectFileRaceTest::RunTest(const FString&)
{
	const FString Folder = FreshFolder(TEXT("Races"));
	int32 Runs = 0, Acted = 0;
	for (const EScenario Scenario : {EScenario::Replace, EScenario::Create, EScenario::Write, EScenario::Remove})
	{
		// The steps a clean run passes.
		FString Error;
		int32 Steps = 0;
		{
			const FMcpProjectFileStamp Stamp = Start(Folder, Scenario);
			FStepHook Hook(-1, nullptr);
			TestTrue(FString::Printf(TEXT("%s: a clean run does it"), ScenarioNames[uint8(Scenario)]), Run(Folder, Scenario, Stamp, Error));
			Steps = Hook.Count;
		}
		TestTrue(FString::Printf(TEXT("%s: the writer passes its steps"), ScenarioNames[uint8(Scenario)]), Steps >= 4);
		for (int32 At = 0; At < Steps; ++At)
		{
			for (const EAct Kind : {EAct::RenameOver, EAct::CreateAt, EAct::Remove})
			{
				const FMcpProjectFileStamp Stamp = Start(Folder, Scenario);
				FActed Did;
				FString StepName;
				bool bReply = false, bChanged = false;
				Error.Reset();
				{
					FStepHook Hook(At, [&](const char* Step) { StepName = UTF8_TO_TCHAR(Step); Act(Folder, Kind, Step, Did); });
					bReply = Run(Folder, Scenario, Stamp, Error, &bChanged);
				}
				const FString What = FString::Printf(TEXT("%s, %s at step %d (%s)"), ScenarioNames[uint8(Scenario)], ActNames[uint8(Kind)], At, *StepName);
				const TMap<FString, TArray<uint8>> Files = FilesIn(Folder);
				const bool bOursAtName = Holds(Folder / Leaf, Ours());
				++Runs;
				Acted += Did.bDone ? 1 : 0;
				TestEqual(What + TEXT(": no folder of the writer's own is left"), OpFoldersIn(Folder), 0);
				if (Scenario == EScenario::Write)
				{
					// Last writer wins: the name holds one whole file, ours when the reply says so and nothing came after.
					TestTrue(What + TEXT(": the name holds one whole file"), bOursAtName || Holds(Folder / Leaf, Theirs()) || (Did.bDone && Kind == EAct::Remove));
					TestTrue(What + TEXT(": a true reply put ours there"), !bReply || bOursAtName || Did.bAfterLook);
					continue;
				}
				TestTrue(What + TEXT(": the other program's file is not lost"), !Did.bPutTheirs || AnyHolds(Files, Theirs()));
				// A true reply replaced or removed it; one that says its file was replaced in turn did too; otherwise only the
				// other program took it.
				const bool bSuperseded = !bReply && Error.Contains(TEXT("has replaced or removed it since"));
				TestTrue(What + TEXT(": the expected file is gone only when replaced, removed, or taken by the other program"),
					Scenario == EScenario::Create || AnyHolds(Files, Initial()) || bReply || bSuperseded || Did.bTookInitial);
				if (Scenario == EScenario::Replace && !bReply)
					TestEqual(What + TEXT(": a refusal says whether the file is at its name"), bChanged, !Holds(Folder / Leaf, Initial()) && !Did.bTookInitial);
				if (Scenario != EScenario::Remove)
				{
					TestTrue(What + TEXT(": a true reply put ours at the name"), !bReply || bOursAtName || Did.bAfterLook);
					TestTrue(What + TEXT(": a refusal leaves ours nowhere"), bReply || !AnyHolds(Files, Ours()));
				}
				if (!bReply) TestFalse(What + TEXT(": a refusal says why"), Error.IsEmpty());
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d runs, the other program acted in %d"), Runs, Acted));
	TestTrue(TEXT("the other program acted at many steps"), Acted > Runs / 3);
	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}
#endif
