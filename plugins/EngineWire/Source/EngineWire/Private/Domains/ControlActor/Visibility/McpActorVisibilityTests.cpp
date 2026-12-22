// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlActor/McpActorSupport.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Tests/McpTestFixtures.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpActorVisibilityCallerPathsTest, "EngineWire.ControlActor.VisibilityCallerPaths",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// set_visibility passes an actor's visibility on to the actors attached below it, at any depth, so each of them that
// lies outside the caller's paths is named before anything changes; inside them, or with no caller active, none is.
bool FMcpActorVisibilityCallerPathsTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  if (!TestNotNull(TEXT("an editor world"), World)) {
    return false;
  }
  AStaticMeshActor *Parent = World->SpawnActor<AStaticMeshActor>();
  AStaticMeshActor *Child = World->SpawnActor<AStaticMeshActor>();
  AStaticMeshActor *Grandchild = World->SpawnActor<AStaticMeshActor>();
  const bool bMade = TestTrue(TEXT("three actors in a level"), Parent && Child && Grandchild && Parent->GetLevel());
  if (bMade) {
    Child->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
    Grandchild->AttachToActor(Child, FAttachmentTransformRules::KeepWorldTransform);
    const FString Unique = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FMcpCapabilityPrincipal Inside = McpTestPrincipal(TEXT("scoped:visibility"), {EMcpCapabilityScope::Write},
                                                            {Parent->GetLevel()->GetOutermost()->GetName()});
    const FMcpCapabilityPrincipal Outside = McpTestPrincipal(TEXT("scoped:visibility"), {EMcpCapabilityScope::Write},
                                                             {TEXT("/Game/McpVisibilityElsewhere_") + Unique});
    TestEqual(TEXT("both actors below are found, the one two down too"), McpActorsBelow(Parent).Num(), 2);
    TestEqual(TEXT("with no caller active nothing below is outside"), McpActorsBelowOutside({Parent}).Num(), 0);
    {
      const McpCapabilityPrincipal::FActiveRequestScope Scope(&Inside);
      TestEqual(TEXT("a caller whose paths hold the level may change all of it"), McpActorsBelowOutside({Parent}).Num(), 0);
    }
    {
      const McpCapabilityPrincipal::FActiveRequestScope Scope(&Outside);
      const TArray<FString> Named = McpActorsBelowOutside({Parent, Child});
      TestTrue(TEXT("a caller whose paths do not hold it is shown each actor below, once"),
               Named.Num() == 2 && Named.Contains(McpActorRef(Child)) && Named.Contains(McpActorRef(Grandchild)));
    }
  }
  for (AActor *Made : {static_cast<AActor *>(Grandchild), static_cast<AActor *>(Child), static_cast<AActor *>(Parent)}) {
    if (Made) {
      World->EditorDestroyActor(Made, false);
    }
  }
  return bMade;
}
#endif
