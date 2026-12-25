#include "Foundation/Viewport/McpPlayerPicture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "Particles/ParticleSystemComponent.h"
#include "SceneView.h"

// A 16 by 9 picture 90 degrees across is 58.7 degrees high, so what lies 35 degrees below the line of sight is out of
// it, though inside a round cone of half the field of view.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpPlayerPictureTest,
    "EngineWire.Foundation.PlayerPicture",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpPlayerPictureTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  FSceneViewProjectionData View;
  View.ViewOrigin = FVector(0.0, 0.0, 500.0);
  View.ViewRotationMatrix = FInverseRotationMatrix(FRotator::ZeroRotator) *
                            FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
  View.ProjectionMatrix = FReversedZPerspectiveMatrix(FMath::DegreesToRadians(45.0f), 16.0f, 9.0f, 10.0f);
  const FMatrix Picture = View.ComputeViewProjectionMatrix();
  const auto Edge = [&Picture](const FVector &Centre, double Half) {
    return FString(McpPastPictureEdge(FBox(Centre - FVector(Half), Centre + FVector(Half)), Picture));
  };
  TestEqual(TEXT("ahead: inside"), Edge(FVector(1000, 0, 500), 50), FString());
  TestEqual(TEXT("35 degrees below: out over the bottom"), Edge(FVector(1000, 0, -200), 50), FString(TEXT("bottom")));
  TestEqual(TEXT("as far above: out over the top"), Edge(FVector(1000, 0, 1200), 50), FString(TEXT("top")));
  TestEqual(TEXT("35 degrees to the side: inside, the picture is wider than high"), Edge(FVector(1000, 700, 500), 50), FString());
  TestEqual(TEXT("far right"), Edge(FVector(1000, 1200, 500), 50), FString(TEXT("right")));
  TestEqual(TEXT("far left"), Edge(FVector(1000, -1200, 500), 50), FString(TEXT("left")));
  TestEqual(TEXT("behind the camera"), Edge(FVector(-1000, 0, 500), 50), FString(TEXT("behind")));
  TestEqual(TEXT("cut by the bottom edge: some of it is inside"), Edge(FVector(1000, 0, -62), 50), FString());
  TestEqual(TEXT("a box around the camera"), Edge(FVector(0, 0, 500), 300), FString());

  // An effect is named only while the picture takes it in: every picture of a still viewport was warned of.
  UWorld *World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
  AActor *Fire = World ? World->SpawnActor<AActor>() : nullptr;
  if (TestNotNull(TEXT("an actor for the effect"), Fire)) {
    UParticleSystemComponent *Flame = NewObject<UParticleSystemComponent>(Fire);
    Fire->SetRootComponent(Flame);
    Flame->RegisterComponent();
    Fire->SetActorLocation(FVector(1000, 0, 500));
    TestEqual(TEXT("an effect ahead is in it"), McpEffectInPicture(World, Picture), McpActorRef(Fire));
    Fire->SetActorLocation(FVector(-1000, 0, 500));
    TestEqual(TEXT("one behind the camera is not"), McpEffectInPicture(World, Picture), FString());
    Fire->Destroy();
  }

  // Niagara runs no system in an editor that does not render: the run with rendering is the one that tells.
  UNiagaraSystem *Fountain = FApp::CanEverRender()
      ? LoadObject<UNiagaraSystem>(nullptr, TEXT("/Niagara/DefaultAssets/Templates/Systems/FountainLightweight.FountainLightweight")) : nullptr;
  if (AActor *Spray = World && Fountain ? World->SpawnActor<AActor>() : nullptr) {
    UNiagaraComponent *Jet = NewObject<UNiagaraComponent>(Spray);
    Jet->SetAsset(Fountain);
    Spray->SetRootComponent(Jet);
    Jet->RegisterComponent();
    const auto Age = [Jet] {
      const FNiagaraSystemInstanceControllerConstPtr Running = Jet->GetSystemInstanceController();
      return Running.IsValid() && Running->IsValid() ? Running->GetAge() : 0.0f;
    };
    const auto Ran = [&Age, World, &Picture] {
      McpRunEffectsInPicture(World, Picture);
      return Age();
    };
    Spray->SetActorLocation(FVector(-1000, 0, 500));
    TestEqual(TEXT("an effect behind the camera stands still"), Ran(), 0.0f);
    Spray->SetActorLocation(FVector(1000, 0, 500));
    const float Once = Ran();
    TestTrue(FString::Printf(TEXT("one ahead has run for the picture (%.2f s)"), Once), FMath::IsNearlyEqual(Once, 3.0f, 0.1f));
    TestEqual(TEXT("and is not run on by its next pass"), Ran(), Once);
    McpResetEffectsRun();
    TestTrue(TEXT("the picture taken, it stands at its start again"), Age() < 0.1f);
    Spray->Destroy();
  }
  return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
