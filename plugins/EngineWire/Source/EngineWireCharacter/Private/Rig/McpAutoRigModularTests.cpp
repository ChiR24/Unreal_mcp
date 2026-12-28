// Copyright (c) 2025 EngineWire Contributors

#include "McpRigSolvers.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperationsAssetDelete.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAutoRigModularTest, "EngineWire.Character.ModularRig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine's own mannequin rigged from its skeleton: every module takes the bones found for it and holds the rest pose. How a
// module is named, set and asked for its controls differs between UE 5.8 and 5.9, and only the whole assembly shows it.
bool FMcpAutoRigModularTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!McpRequireIsolatedTest(*this)) return false;
	if (!McpRig::FindSolver<McpRig::IModularRigSolver>())
	{
		AddInfo(TEXT("This engine has no modular rig controller, or Control Rig is off."));
		return true;
	}
	// The engine's own Finger module reads an empty array while its connectors are still to be joined, and logs it.
	AddExpectedError(TEXT("out of bounds"), EAutomationExpectedErrorFlags::Contains, -1);
	// UE 5.8 checks the state of a transform in two places, and the engine's Shoulder module trips both, once a session each: in the log
	// and as a failure of the running test. 5.9 has no such check.
	AddExpectedError(TEXT("LogOutputDevice"), EAutomationExpectedErrorFlags::Contains, -1);
	AddExpectedError(TEXT("GetDirtyState\\(\\)|GetDirtyFlag"), EAutomationExpectedErrorFlags::Contains, -1);
	const FString Path = TEXT("/Game/_McpScratch/CR_Modular_") + FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8);
	const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
	Payload->SetStringField(TEXT("action"), TEXT("assemble_modular_rig"));
	Payload->SetStringField(TEXT("skeletalMeshPath"), TEXT("/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP"));
	Payload->SetStringField(TEXT("outputPath"), Path);
	Payload->SetBoolField(TEXT("save"), false);
	const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("modular-rig"), [&]
		{ GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(TEXT("modular-rig"), TEXT("animation_physics"), Payload, nullptr); }, false);
	AddInfo(Reply.Message);
	TestTrue(FString::Printf(TEXT("the rig is assembled (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result.IsValid());
	const TArray<TSharedPtr<FJsonValue>>* Modules = nullptr;
	if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("modules"), Modules))
	{
		TestTrue(TEXT("a module for each limb, the spine and the neck"), Modules->Num() >= 7);
		for (const TSharedPtr<FJsonValue>& Each : *Modules)
		{
			const TSharedPtr<FJsonObject> Row = Each->AsObject();
			FString Module, Skipped;
			Row->TryGetStringField(TEXT("module"), Module);
			Row->TryGetStringField(TEXT("skipped"), Skipped);
			TestEqual(Module + TEXT(" is in the rig"), Skipped, FString());
			bool bLeftSet = true;
			Row->TryGetBoolField(TEXT("leftAxisSet"), bLeftSet);
			TestTrue(Module + TEXT(" takes the settings written into it"), bLeftSet);
		}
	}
	const TSharedPtr<FJsonObject>* Proof = nullptr;
	const TSharedPtr<FJsonObject>* Rules = nullptr;
	if (Reply.Result.IsValid() && Reply.Result->TryGetObjectField(TEXT("proof"), Proof) && (*Proof)->TryGetObjectField(TEXT("rules"), Rules))
	{
		for (const TCHAR* Rule : {TEXT("modules"), TEXT("connectors"), TEXT("controls"), TEXT("rest_pose")})
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Text;
			const bool bRead = (*Rules)->TryGetObjectField(Rule, Row);
			if (bRead) (*Row)->TryGetStringField(TEXT("text"), Text);
			TestTrue(FString::Printf(TEXT("%s: %s"), Rule, *Text), bRead && (*Row)->GetNumberField(TEXT("checked")) > 0 && (*Row)->GetNumberField(TEXT("failed")) == 0);
		}
	}
	McpSafeOperations::McpDeleteAssetAndFile(Path + TEXT(".") + FPackageName::GetShortName(Path));
	return true;
}
#endif
