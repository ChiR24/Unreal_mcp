#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSaveAllCountTest, "EngineWire.PathGate.SaveAllCount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateSaveAllCount
{
// control_editor save_all as Caller (null: the owner) through the in-process dispatch entry, its reply as the handler
// sent it. It names only Named, a package nobody made, so every dirty package is left as it is and nothing is written.
FMcpCapturedResponse SaveOnly(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const FString& Id,
	const FString& Named)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("save_all"));
	const TArray<TSharedPtr<FJsonValue>> Paths = {MakeShared<FJsonValueString>(Named)};
	Body->SetArrayField(TEXT("assetPaths"), Paths);
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("control_editor"), Body, nullptr); }, false);
}

// The reply whole: its message and every field, as one string to compare.
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// The packages the reply says it left dirty.
TArray<FString> LeftDirty(const FMcpCapturedResponse& Reply)
{
	TArray<FString> Names;
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("leftDirtyPackages"), Listed))
	{
		for (const TSharedPtr<FJsonValue>& Name : *Listed)
		{
			Names.Add(Name.IsValid() ? Name->AsString() : FString());
		}
	}
	return Names;
}
} // namespace McpPathGateSaveAllCount

// Team A saves while Team B has 0, 1 and then 2 packages dirty. How many packages another team left unsaved moves each
// time it edits or saves, so Team A's reply counts only its own: its message and every field are the same each time,
// its one dirty package is the one it is told it left. The owner's reply still counts and names every dirty package.
bool FMcpPathGateSaveAllCountTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSaveAllCount;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	if (!TestNotNull(TEXT("the EngineWire subsystem"), Bridge))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	UPhysicalMaterial* Own = Fixture.Make<UPhysicalMaterial>(Fixture.TeamA, TEXT("PM_Own"));
	UPhysicalMaterial* BossOne = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BossOne"));
	UPhysicalMaterial* BossTwo = Fixture.Make<UPhysicalMaterial>(Fixture.TeamB, TEXT("PM_BossTwo"));
	Own->GetOutermost()->SetDirtyFlag(true);
	const FString Named = Fixture.TeamA + TEXT("/PM_NeverMade");

	const FMcpCapturedResponse None = SaveOnly(*Bridge, &Fixture.A, TEXT("save-all-count-a0"), Named);
	BossOne->GetOutermost()->SetDirtyFlag(true);
	const FMcpCapturedResponse One = SaveOnly(*Bridge, &Fixture.A, TEXT("save-all-count-a1"), Named);
	BossTwo->GetOutermost()->SetDirtyFlag(true);
	const FMcpCapturedResponse Two = SaveOnly(*Bridge, &Fixture.A, TEXT("save-all-count-a2"), Named);

	TestTrue(TEXT("Team A's save_all answers"), None.bCaptured && None.bSuccess);
	TestEqual(TEXT("Team A's reply is the same with one of Team B's packages dirty as with none"), Whole(One), Whole(None));
	TestEqual(TEXT("and with two"), Whole(Two), Whole(None));
	TestTrue(TEXT("its message counts its own package left dirty only"), None.Message.Contains(TEXT("left 1 other dirty package(s) unsaved")));
	const TArray<FString> OwnLeft = LeftDirty(None);
	TestTrue(TEXT("which it is told by name"), OwnLeft.Num() == 1 && OwnLeft.Contains(FMcpPathGateFixture::PathOf(Own)));
	TestFalse(TEXT("and nothing of Team B's is named"), Whole(Two).Contains(Fixture.TeamB));

	const FMcpCapturedResponse Owner = SaveOnly(*Bridge, nullptr, TEXT("save-all-count-owner"), Named);
	const TArray<FString> OwnerLeft = LeftDirty(Owner);
	TestTrue(TEXT("the owner's save_all answers"), Owner.bCaptured && Owner.bSuccess);
	TestTrue(TEXT("the owner is told it left both teams' dirty packages"), OwnerLeft.Contains(FMcpPathGateFixture::PathOf(Own)) &&
		OwnerLeft.Contains(FMcpPathGateFixture::PathOf(BossOne)) && OwnerLeft.Contains(FMcpPathGateFixture::PathOf(BossTwo)));
	TestTrue(TEXT("and its message counts every one it names"), Owner.Message.Contains(
		FString::Printf(TEXT("left %d other dirty package(s) unsaved)"), OwnerLeft.Num())));
	TestTrue(TEXT("nothing was saved"), Own->GetOutermost()->IsDirty() && BossOne->GetOutermost()->IsDirty() && BossTwo->GetOutermost()->IsDirty());
	return true;
}
#endif
