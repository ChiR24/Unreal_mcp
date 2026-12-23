// McpCapabilityGapsTests.cpp — a search nothing clearly matched is kept in the capability gap log and read back with how
// often it was asked, apart from the Python runs, whose own rows stay as they were.

#include "Domains/SystemControl/Python/McpPythonCoverage.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCapabilityGapsTest, "EngineWire.SystemControl.CapabilityGaps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpCapabilityGapsTest::RunTest(const FString&)
{
	using namespace McpPythonCoverage;
	const auto List = []
	{
		const FString Id = TEXT("capability-gaps-test");
		return McpCaptureResponse(Id, [&Id]
		{
			HandleListGaps(*GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), Id, MakeShared<FJsonObject>(), nullptr);
		}, false);
	};
	// The project's own log is put back as it was.
	const FString Path = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EngineWire"), TEXT("CapabilityGaps.jsonl"));
	FString Before;
	const bool bHadLog = FFileHelper::LoadFileToString(Before, *Path);
	ON_SCOPE_EXIT
	{
		if (bHadLog) FFileHelper::SaveStringToFile(Before, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*Path);
	};

	const FMcpCapturedResponse Empty = List();
	if (!TestTrue(TEXT("the log reads"), Empty.bSuccess)) return true;
	const int32 Runs = static_cast<int32>(Empty.Result->GetNumberField(TEXT("runs")));

	const FString Once = TEXT("Gap Test ") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	RecordSearch(TEXT("send an email"), {});
	RecordSearch(Once, {TEXT("control_actor.spawn"), TEXT("blueprint.create")});
	RecordSearch(TEXT("  ") + Once.ToUpper(), {TEXT("control_actor.find")});
	RecordRun(TEXT("gap test run"), TEXT("0"), true, {}, {TEXT("no_such_call_of_a_test")});

	const FMcpCapturedResponse After = List();
	TestEqual(TEXT("a search is no Python run"), static_cast<int32>(After.Result->GetNumberField(TEXT("runs"))), Runs + 1);
	const TSharedPtr<FJsonObject>* Found = nullptr;
	for (const TSharedPtr<FJsonValue>& Row : After.Result->GetArrayField(TEXT("searches")))
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Row->TryGetObject(Object) && (*Object)->GetStringField(TEXT("query")).Equals(Once, ESearchCase::IgnoreCase)) Found = Object;
	}
	if (TestTrue(TEXT("the search is listed"), Found != nullptr))
	{
		TestEqual(TEXT("once, however it was typed, with how often it was asked"), static_cast<int32>((*Found)->GetNumberField(TEXT("times"))), 2);
		TestEqual(TEXT("with the rows it last got"), (*Found)->GetArrayField(TEXT("nearest"))[0]->AsString(), FString(TEXT("control_actor.find")));
		TestTrue(TEXT("and when"), (*Found)->HasField(TEXT("time")));
	}
	FMcpCapabilityPrincipal Held;
	Held.Identity = TEXT("capability-gaps-test");
	Held.AllowedPathPrefixes = {TEXT("/Game/Mine")};
	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Held);
		TestEqual(TEXT("a caller held to paths is not shown what others typed"), List().Result->GetArrayField(TEXT("searches")).Num(), 0);
	}
	TestTrue(*FString::Printf(TEXT("the message counts them (%s)"), *After.Message), After.Message.Contains(TEXT("no capability clearly matched")));
	return true;
}
#endif
