#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#if __has_include("StaticMeshComponentLODInfo.h")
#include "StaticMeshComponentLODInfo.h" // StaticMeshComponent.h held FStaticMeshComponentLODInfo before
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateExplainLitTest, "EngineWire.PathGate.ExplainLit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateExplainLit
{
// What inspect explain_lit tells Caller (null: the owner) of the light ExplainLitLamp against the cube ExplainLitCube:
// the built check's detail, empty where that check did not fail, "no reply" where the call did not answer.
FString Built(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("explain_lit"));
	Body->SetStringField(TEXT("actorName"), TEXT("ExplainLitLamp"));
	Body->SetStringField(TEXT("targetActor"), TEXT("ExplainLitCube"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("inspect"), Body, nullptr); }, false);
	const TArray<TSharedPtr<FJsonValue>>* Checks = nullptr;
	if (!Reply.bSuccess || !Reply.Result.IsValid() || !Reply.Result->TryGetArrayField(TEXT("checks"), Checks))
	{
		return TEXT("no reply: ") + Reply.ErrorCode + TEXT(" ") + Reply.Message;
	}
	for (const TSharedPtr<FJsonValue>& Check : *Checks)
	{
		FString Code;
		if (Check->AsObject()->TryGetStringField(TEXT("code"), Code) && Code == TEXT("UNBUILT_LIGHTING"))
		{
			return Check->AsObject()->GetStringField(TEXT("detail"));
		}
	}
	return FString();
}

// The world's count of objects with unbuilt lighting, as the renderer keeps it over every level loaded in it, until this goes.
struct FUnbuiltInWorld
{
	FUnbuiltInWorld(UWorld& InWorld, uint32 Count) : World(InWorld), Before(InWorld.NumLightingUnbuiltObjects) { World.NumLightingUnbuiltObjects = Count; }
	~FUnbuiltInWorld() { World.NumLightingUnbuiltObjects = Before; }
	UWorld& World;
	const uint32 Before;
};
} // namespace McpPathGateExplainLit

// Team A's level, streamed into the open level, holds a static light with built lighting and a static cube. The owner is
// told of the world's objects with unbuilt lighting, other teams' among them; Team A is told whether its light's and its
// cube's own built lighting is there, so a cube moved since the build is unbuilt though the light's own data stays, and
// never how many objects of the world are unbuilt.
bool FMcpPathGateExplainLitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateExplainLit;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Bridge || !Open || !Mesh || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem, editor level or cube, or Play runs; explain_lit cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	UPackage* Package = McpCreatePackageOrNull(Fixture.TeamA + TEXT("/L_ExplainLit"));
	UWorld* Ours = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(TEXT("L_ExplainLit")), Package, true) : nullptr;
	APointLight* Lamp = Ours ? Ours->SpawnActor<APointLight>(APointLight::StaticClass(), FTransform(FVector(0.0, 0.0, 200.0))) : nullptr;
	AStaticMeshActor* Cube = Ours ? Ours->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity) : nullptr;
	if (!TestTrue(TEXT("a level of Team A's with a light and a cube"), Lamp && Cube))
	{
		if (Ours) Ours->DestroyWorld(false);
		return false;
	}
	Fixture.Packages.Add(Package);
	Lamp->SetActorLabel(TEXT("ExplainLitLamp"));
	Lamp->SetMobility(EComponentMobility::Static);
	Cube->SetActorLabel(TEXT("ExplainLitCube"));
	UStaticMeshComponent* Surface = Cube->GetStaticMeshComponent();
	Surface->SetStaticMesh(Mesh);
	McpPathGateStreamIn(*Open, *Ours);

	ULightComponent* Light = Lamp->GetLightComponent();
	{
		const FUnbuiltInWorld Count(*Open, 7);
		TestTrue(TEXT("Team A is told its light has no built lighting"), Built(*Bridge, &Own, TEXT("path-gate-lit-none")).Contains(TEXT("its lighting is not built")));
		Ours->PersistentLevel->MapBuildData = NewObject<UMapBuildDataRegistry>(GetTransientPackage());
		Ours->PersistentLevel->MapBuildData->FindOrAllocateLightBuildData(Light->LightGuid, false);
		TestTrue(TEXT("the light's own built lighting is there"), Light->IsPrecomputedLightingValid());
		const FString Moved = Built(*Bridge, &Own, TEXT("path-gate-lit-moved"));
		TestTrue(TEXT("and then that its cube has none"), Moved.Contains(TEXT("'ExplainLitCube' has unbuilt lighting")));
		TestFalse(TEXT("not how many objects of the world have none"), Moved.Contains(TEXT("7")));
		// The cube's own built lighting, as a build leaves it on each LOD.
		Surface->SetLODDataCount(Mesh->GetNumLODs(), Mesh->GetNumLODs());
		for (FStaticMeshComponentLODInfo& Lod : Surface->LODData)
		{
			Lod.OverrideMapBuildData = MakeUnique<FMeshMapBuildData>();
		}
		TestTrue(TEXT("the cube's is there"), Surface->IsPrecomputedLightingValid());
		TestEqual(TEXT("Team A is told of nothing unbuilt, whatever the rest of the world has"), Built(*Bridge, &Own, TEXT("path-gate-lit-built")), FString());
		TestTrue(TEXT("the owner is told of the world's seven"), Built(*Bridge, nullptr, TEXT("path-gate-lit-owner")).Contains(TEXT("7 object(s)")));
	}
	for (FStaticMeshComponentLODInfo& Lod : Surface->LODData)
	{
		Lod.OverrideMapBuildData.Reset();
	}
	Ours->PersistentLevel->MapBuildData = nullptr;
	McpPathGateStreamOut(*Open, *Ours);
	Ours->DestroyWorld(false);
	return true;
}
#endif
