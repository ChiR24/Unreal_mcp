#include "Tests/PathGate/McpPathGateFixture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPathGateAuditCacheTest, "EngineWire.PathGate.AuditCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpPathGateAuditCache
{
// control_actor audit_placement of the actors named AuditCacheOwn, as Caller (null: the owner), its reply as the
// handler sent it.
FMcpCapturedResponse Audit(UEngineWireSubsystem& Bridge, const FMcpCapabilityPrincipal* Caller, const TCHAR* Id)
{
	const TSharedPtr<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("action"), TEXT("audit_placement"));
	Body->SetStringField(TEXT("nameFilter"), TEXT("AuditCacheOwn"));
	const McpCapabilityPrincipal::FActiveRequestScope Scope(Caller);
	return McpCaptureResponse(Id, [&Bridge, Id, &Body]() { Bridge.RunHandlerInProcess(Id, TEXT("control_actor"), Body, nullptr); }, false);
}

// The reply whole: its code, message and every field, as one string to compare.
FString Whole(const FMcpCapturedResponse& Reply)
{
	FString Out = Reply.ErrorCode + TEXT("\n") + Reply.Message + TEXT("\n");
	if (Reply.Result.IsValid())
	{
		FString Json; // the writer replaces what its string held
		FJsonSerializer::Serialize(Reply.Result.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json));
		Out += Json;
	}
	return Out;
}

// The reply's incremental block: what the sweep reused and why.
TSharedPtr<FJsonObject> Incremental(const FMcpCapturedResponse& Reply)
{
	const TSharedPtr<FJsonObject>* Block = nullptr;
	return Reply.Result.IsValid() && Reply.Result->TryGetObjectField(TEXT("incremental"), Block) ? *Block : nullptr;
}

// A level of Folder's team, never saved, holding a cube named and labelled Name, streamed into Open: every team's in one
// place away from the open level's content, whose own cubes would be twins of these at the origin.
UWorld* LevelWithCube(FMcpPathGateFixture& Fixture, const FString& Folder, const TCHAR* Level, const TCHAR* Name, UWorld* Open,
	AStaticMeshActor*& OutCube)
{
	UPackage* Package = McpCreatePackageOrNull(Folder + TEXT("/") + Level);
	UWorld* World = Package ? UWorld::CreateWorld(EWorldType::Editor, false, FName(Level), Package, true) : nullptr;
	OutCube = nullptr;
	if (!World)
	{
		return nullptr;
	}
	Fixture.Packages.Add(Package);
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World->PersistentLevel, AStaticMeshActor::StaticClass(), FName(Name));
	OutCube = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FVector(-61520.0, 44870.0, 10310.0)), Params);
	if (OutCube)
	{
		OutCube->SetActorLabel(Name);
		OutCube->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
	}
	McpPathGateStreamIn(*Open, *World);
	Package->SetDirtyFlag(false);
	return World;
}
} // namespace McpPathGateAuditCache

// Team A's cube and Team B's identical cube stand in the same place, in their own levels streamed into the open level.
// A change watch looking for a twin of Team A's cube found Team B's: now it finds none for Team A and Team B's for the
// owner. audit_placement reused results between sweeps of a held caller and told it how many actors had changed since
// its last and why it swept in full, so Team B moving its cube moved what Team A was told; now a held caller is swept
// in full each time, told the same words, and no count of what changed. The owner's sweep still counts them.
bool FMcpPathGateAuditCacheTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpPathGateAuditCache;
	UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
	UWorld* Open = McpHandlerUtils::GetEditorWorldUnheld();
	if (!Bridge || !Open || McpHandlerUtils::IsPlaySessionRunning())
	{
		AddError(TEXT("No editor subsystem or editor level, or Play runs; the audit cache cannot be proven here."));
		return false;
	}
	FMcpPathGateFixture Fixture;
	FMcpCapabilityPrincipal Own = Fixture.A;
	Own.AllowedPathPrefixes = {Open->GetOutermost()->GetName(), Fixture.TeamA}; // the open map alone, not its folder
	AStaticMeshActor* OwnCube = nullptr;
	AStaticMeshActor* TheirCube = nullptr;
	UWorld* Ours = LevelWithCube(Fixture, Fixture.TeamA, TEXT("L_AuditCacheOurs"), TEXT("AuditCacheOwn"), Open, OwnCube);
	UWorld* Theirs = LevelWithCube(Fixture, Fixture.TeamB, TEXT("L_AuditCacheTheirs"), TEXT("AuditCacheTheirs"), Open, TheirCube);
	if (!TestTrue(TEXT("a cube in a level of each team's"), OwnCube && TheirCube))
	{
		for (UWorld* Level : {Ours, Theirs})
		{
			if (Level)
			{
				McpPathGateStreamOut(*Open, *Level);
				Level->DestroyWorld(false);
			}
		}
		return false;
	}

	{
		const McpCapabilityPrincipal::FActiveRequestScope Scope(&Own);
		TestNull(TEXT("Team A's cube has no twin it is told of"), McpContentAudit::FindTwin(OwnCube));
	}
	TestTrue(TEXT("the owner's has Team B's"), McpContentAudit::FindTwin(OwnCube) == TheirCube);

	Audit(*Bridge, &Own, TEXT("path-gate-audit-cache-warm"));
	TheirCube->SetActorLocation(TheirCube->GetActorLocation() + FVector(0.0, 0.0, 5000.0));
	const FMcpCapturedResponse AfterMove = Audit(*Bridge, &Own, TEXT("path-gate-audit-cache-moved"));
	const FMcpCapturedResponse Still = Audit(*Bridge, &Own, TEXT("path-gate-audit-cache-still"));
	const FMcpCapturedResponse Owner = Audit(*Bridge, nullptr, TEXT("path-gate-audit-cache-owner"));
	const TSharedPtr<FJsonObject> Moved = Incremental(AfterMove);
	TestTrue(TEXT("audit_placement answers Team A"), AfterMove.bCaptured && AfterMove.bSuccess && Moved.IsValid());
	TestTrue(TEXT("swept in full"), Moved.IsValid() && Moved->GetStringField(TEXT("mode")) == TEXT("full"));
	TestFalse(TEXT("with no count of what changed"), Moved.IsValid() && Moved->HasField(TEXT("changed")));
	TestEqual(TEXT("the same whether Team B's cube just moved or not"), Whole(AfterMove), Whole(Still));
	TestFalse(TEXT("naming nothing of Team B's"), Whole(AfterMove).Contains(TEXT("AuditCacheTheirs")) || Whole(AfterMove).Contains(TEXT("TeamB")));
	TestTrue(TEXT("the owner is told how many actors changed"), Incremental(Owner).IsValid() && Incremental(Owner)->HasField(TEXT("changed")));

	for (UWorld* Level : {Ours, Theirs})
	{
		McpPathGateStreamOut(*Open, *Level);
		Level->DestroyWorld(false);
	}
	return true;
}
#endif
