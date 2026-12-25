#include "McpPCGPrivate.h"
#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_PCG
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"
#include "Engine/StaticMesh.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Decompile/McpPcgGeneration.h"
#include "Decompile/McpPlacementBefore.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreservePcgPlacement, "EngineWire.Preservation.PcgPlacement", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreservePcgPlacement::RunTest(const FString&)
{
    FPreviewScene Preview;
    UWorld* World = Preview.GetWorld();
    AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>();
    if (!TestNotNull(TEXT("actor"), Actor)) return false;
    Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
    Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    UPCGComponent* Idle = NewObject<UPCGComponent>(Actor);
    McpPCGHandlers::FGeneration Unscheduled(*Idle, false);
    TestFalse(TEXT("no graph means no completed generation"), Unscheduled.Complete(World));
    McpPlacement::FOriginalPlacement Original(Actor);
    TestTrue(TEXT("exactly the actor measured"), Original.Current(World));
    Actor->GetStaticMeshComponent()->SetMaterial(0, UMaterial::GetDefaultMaterial(MD_Surface));
    TestFalse(TEXT("a material edit invalidates replacement"), Original.Current(World));
    McpPlacement::FOriginalPlacement AfterMaterial(Actor);
    TestTrue(TEXT("material snapshot matches"), AfterMaterial.Current(World));
    Actor->SetActorLocation(FVector(25,0,0));
    TestFalse(TEXT("changed while waiting"), AfterMaterial.Current(World));
    return true;
}
#endif
