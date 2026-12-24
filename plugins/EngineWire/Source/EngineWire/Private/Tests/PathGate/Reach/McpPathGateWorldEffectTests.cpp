#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LightComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Tests/McpTestFixtures.h"
#include "Tests/PathGate/McpPathGateFixture.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateWorldEffectTest, "EngineWire.PathGate.WorldEffect",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateWorldEffect
{
// Tool's Body as Caller (null: the owner) through the in-process dispatch entry, its reply captured.
FMcpCapturedResponse Ask(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Tool,
	const TSharedPtr<FJsonObject>& Body)
{
	const FString Id = FString::Printf(TEXT("path-gate-world-effect-%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, &Id, Tool, &Body]() { Bridge.RunHandlerInProcess(Id, Tool, Body, nullptr); }, false);
}

// The PCG partition grid at Scope, by a size under the least the engine allows: whoever may set the world's grid is told
// so (INVALID_ARGUMENT), and nothing is changed by either.
TSharedPtr<FJsonObject> Grid(const TCHAR* Scope)
{
	const TSharedPtr<FJsonObject> Body = McpTestFields({ { TEXT("action"), TEXT("set_pcg_partition_grid_size") }, { TEXT("scope"), Scope } });
	Body->SetNumberField(TEXT("gridSize"), 100);
	return Body;
}

TSharedPtr<FJsonObject> Flicker(const TCHAR* Light, bool bOn)
{
	const TSharedPtr<FJsonObject> Body = McpTestFields({ { TEXT("action"), TEXT("set_light_flicker") }, { TEXT("actorName"), Light } });
	Body->SetBoolField(TEXT("enabled"), bOn);
	return Body;
}

// Level streamed into Open, as a sublevel is (its actors' world is Open's, their level and package their own), or not.
void Stream(UWorld& Level, UWorld& Open, bool bIn)
{
	Level.PersistentLevel->OwningWorld = bIn ? &Open : &Level;
	bIn ? Open.AddLevel(Level.PersistentLevel) : Open.RemoveLevel(Level.PersistentLevel);
}
} // namespace McpPathGateWorldEffect

// Variants of confined families that name no content path and reach past the caller's own. The PCG world grid regenerates
// every partitioned component in the world, after the request has ended, other callers' too: refused to Team A even with
// its own map open, while the grid of one component stays open to it. A light's flicker makes and reads its materials in
// /Game/Materials/Lights, outside Team A's folder: refused before it looks, while taking a flicker off is not. The owner
// is refused neither.
bool FMcpPathGateWorldEffectTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateWorldEffect;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the world effects cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	const FString Refused = TEXT("PATH_NOT_PERMITTED");

	const FMcpCapturedResponse OwnerGrid = Ask(*Bridge, nullptr, TEXT("manage_pcg"), Grid(TEXT("world")));
	if (OwnerGrid.ErrorCode.StartsWith(TEXT("PCG_PLUGIN_")))
	{
		AddInfo(TEXT("The PCG plugin is off or was not built in; its world grid is not checked here."));
	}
	else
	{
		TestEqual(TEXT("the owner's world grid is judged by its size"), OwnerGrid.ErrorCode, FString(TEXT("INVALID_ARGUMENT")));
		const FMcpCapturedResponse World = Ask(*Bridge, &Own, TEXT("manage_pcg"), Grid(TEXT("world")));
		TestEqual(TEXT("Team A may not set the world grid"), World.ErrorCode, Refused);
		TestTrue(TEXT("and is told what it may set"), World.Message.Contains(TEXT("'component'")));
		const FMcpCapturedResponse Component = Ask(*Bridge, &Own, TEXT("manage_pcg"), Grid(TEXT("component")));
		// Its handler is reached and asks which component is meant; UE 5.2's component has no such grid.
		TestTrue(TEXT("the grid of one component is not refused it (") + Component.ErrorCode + TEXT(")"),
			Component.ErrorCode == TEXT("NOT_SUPPORTED") ||
			(Component.ErrorCode == TEXT("INVALID_ARGUMENT") && Component.Message.Contains(TEXT("requires actorName"))));
	}

	// A light of Team A's own, in its level beside the open map.
	const TCHAR* const Label = TEXT("McpPathGateFlickerLight");
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/L_Flicker"));
	UWorld* Level = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(TEXT("L_Flicker")), Package, true) : nullptr;
	APointLight* Light = Level ? Level->SpawnActor<APointLight>(APointLight::StaticClass(), FTransform::Identity) : nullptr;
	if (TestNotNull(TEXT("a light in Team A's level"), Light))
	{
		Light->SetActorLabel(Label);
		Stream(*Level, *Open, true);
		TestEqual(TEXT("a flicker outside Team A's paths is refused"), Ask(*Bridge, &Own, TEXT("control_actor"), Flicker(Label, true)).ErrorCode, Refused);
		FMcpCapabilityPrincipal WithBase = Own;
		WithBase.AllowedPathPrefixes.Add(TEXT("/Game/Materials/Lights/MLF_Flicker"));
		TestEqual(TEXT("so is one of a caller allowed the base material alone, not the instances beside it"),
				  Ask(*Bridge, &WithBase, TEXT("control_actor"), Flicker(Label, true)).ErrorCode, Refused);
		TestTrue(TEXT("and none is put on the light"), Light->GetLightComponent()->LightFunctionMaterial == nullptr);
		TestTrue(TEXT("taking one off is not refused"), Ask(*Bridge, &Own, TEXT("control_actor"), Flicker(Label, false)).bSuccess);
		TestTrue(TEXT("nor to the owner"), Ask(*Bridge, nullptr, TEXT("control_actor"), Flicker(Label, false)).bSuccess);
		Stream(*Level, *Open, false);
	}
	if (Package)
	{
		Fixture.Packages.Add(Package);
	}
	if (Level)
	{
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
