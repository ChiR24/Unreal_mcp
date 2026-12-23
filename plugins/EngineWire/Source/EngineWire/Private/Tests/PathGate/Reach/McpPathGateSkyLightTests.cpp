#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateSkyLightTest, "EngineWire.PathGate.SkyLight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateSkyLight
{
// build_environment ensure_single_sky_light as Caller, through the in-process dispatch entry, its reply captured.
FMcpCapturedResponse Ensure(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal& Caller, const TCHAR* Id,
	const TCHAR* Name, const bool bRecapture)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("ensure_single_sky_light"));
	if (Name)
	{
		Body->SetStringField(TEXT("name"), Name);
	}
	if (bRecapture)
	{
		Body->SetBoolField(TEXT("recapture"), true);
	}
	const McpCapabilityPrincipal::FActiveRequestScope Scope(&Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("build_environment"), Body, nullptr); }, false);
}

// The sky lights of the level open in the editor, whoever's level holds each.
TArray<AActor*> SkyLightsInLevel()
{
	return McpHandlerUtils::GetAllLevelActorsUnheld().FilterByPredicate([](const AActor* Actor) { return Actor && Actor->IsA<ASkyLight>(); });
}

// The open level's own sky lights (the level a new project starts in has one), left out of the editor's actor list, as
// a transient actor is, until this goes.
struct FSetAside
{
	const TArray<AActor*> Lights = SkyLightsInLevel();
	FSetAside() { for (AActor* Light : Lights) Light->SetFlags(RF_Transient); }
	~FSetAside() { for (AActor* Light : Lights) Light->ClearFlags(RF_Transient); }
};
} // namespace McpPathGateSkyLight

// The level's one sky light, in Team B's sublevel of the open level, as a caller held to the open level's folder meets
// it: a call that would change nothing succeeds with it counted and not named, and nothing is written to it; a call
// that asks a name (even the label it already bears, so no guess learns its label) or a recapture is refused before
// anything changes.
bool FMcpPathGateSkyLightTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateSkyLight;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the sky light check cannot be proven here."));
		return false;
	}
	const FSetAside Aside;
	if (!TestEqual(TEXT("the open level's own sky lights are set aside"), SkyLightsInLevel().Num(), 0))
	{
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {FPackageName::GetLongPackagePath(Open->GetOutermost()->GetName())};
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamB + TEXT("/L_SkyTheirs"));
	UWorld* Theirs = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(TEXT("L_SkyTheirs")), Package, true) : nullptr;
	if (!TestNotNull(TEXT("Team B's level"), Theirs))
	{
		return false;
	}
	Fixture.Packages.Add(Package);
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(Theirs->PersistentLevel, ASkyLight::StaticClass(), TEXT("SkyTheirs"));
	ASkyLight* Sky = Theirs->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FTransform::Identity, Params);
	if (Sky)
	{
		Sky->SetActorLabel(TEXT("Sky_Label"));
	}
	// Team B's level streamed into the open one: its sky light's world is the open level's, its level and package Team B's.
	Theirs->PersistentLevel->OwningWorld = Open;
	Open->AddLevel(Theirs->PersistentLevel);
	if (TestTrue(TEXT("the open level has one sky light, Team B's"), Sky && SkyLightsInLevel().Num() == 1))
	{
		Package->SetDirtyFlag(false);
		const FMcpCapturedResponse Counted = Ensure(*Bridge, Own, TEXT("path-gate-sky-counted"), nullptr, false);
		TestTrue(TEXT("a call that changes nothing succeeds"), Counted.bCaptured && Counted.bSuccess);
		TestTrue(TEXT("with the sky light counted"), Counted.Result.IsValid() &&
			Counted.Result->HasTypedField<EJson::Number>(TEXT("outsideCallerPaths")) &&
			static_cast<int32>(Counted.Result->GetNumberField(TEXT("outsideCallerPaths"))) == 1);
		const auto NamesTheirs = [Sky](const FString& Text) { return Text.Contains(Sky->GetName()) || Text.Contains(TEXT("Sky_Label")) || Text.Contains(TEXT("TeamB")); };
		TestFalse(TEXT("and not named"), NamesTheirs(Counted.Message) || (Counted.Result.IsValid() && Counted.Result->HasField(TEXT("actorName"))));
		for (const TPair<const TCHAR*, bool>& Write : {TPair<const TCHAR*, bool>(TEXT("Sky_Label"), false), TPair<const TCHAR*, bool>(TEXT("Sky_Main"), false),
			TPair<const TCHAR*, bool>(nullptr, true)})
		{
			const FMcpCapturedResponse Refused = Ensure(*Bridge, Own, TEXT("path-gate-sky-write"), Write.Key, Write.Value);
			const FString What = Write.Value ? FString(TEXT("a recapture")) : FString::Printf(TEXT("the name %s"), Write.Key);
			TestEqual(What + TEXT(" is refused"), Refused.ErrorCode, FString(TEXT("PATH_NOT_PERMITTED")));
			TestFalse(What + TEXT(", naming nothing of Team B's"), NamesTheirs(Refused.Message));
		}
		TestEqual(TEXT("Team B's sky light keeps its label"), Sky->GetActorLabel(), FString(TEXT("Sky_Label")));
		TestFalse(TEXT("and its level is left unchanged"), Package->IsDirty());
		TestEqual(TEXT("and no sky light was spawned beside it"), SkyLightsInLevel().Num(), 1);
	}
	Open->RemoveLevel(Theirs->PersistentLevel);
	Theirs->PersistentLevel->OwningWorld = Theirs;
	Theirs->DestroyWorld(false);
	return true;
}
#endif
