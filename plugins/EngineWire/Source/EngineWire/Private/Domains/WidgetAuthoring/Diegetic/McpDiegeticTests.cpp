// Copyright (c) 2025 EngineWire Contributors

#include "Domains/WidgetAuthoring/Diegetic/McpDiegetic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Engine/EngineBaseTypes.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDiegeticTest, "EngineWire.Widget.Diegetic", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The optics' known answers (18 pt text drawn at 1 cm per Slate unit, 15 m away, 90 degrees across a 1920 screen, is
// 15.36 px; 11.52 px where the vertical view of a 4:3 camera is kept), the scale solve and its inverse, and the
// request's defaults and refusals.
bool FMcpDiegeticTest::RunTest(const FString &) {
  using namespace McpDiegetic;
  FOptics X;
  X.Constraint = AspectRatio_MaintainXFOV;
  const FIntPoint Hd(1920, 1080), Small(1280, 720);
  TestTrue(TEXT("keeping the horizontal view, 18 pt at 15 m is 15.36 px"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, X, Hd), 15.36, 1e-9));
  TestTrue(TEXT("twice as far is half as tall"), FMath::IsNearlyEqual(TextPixels(18, 1, 3000, X, Hd), 7.68, 1e-9));
  FOptics Y;
  Y.Constraint = AspectRatio_MaintainYFOV;
  TestTrue(TEXT("keeping the vertical view of a 4:3 camera, it is 11.52 px"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, Y, Hd), 11.52, 1e-9));
  Y.Aspect = 16.0 / 9.0;
  TestTrue(TEXT("of a 16:9 camera on a 16:9 screen, the same as keeping the horizontal"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, Y, Hd), 15.36, 1e-9));
  Y.bLegacyY = true;
  TestTrue(TEXT("the legacy matrix reads the angle as vertical"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, Y, Hd), 8.64, 1e-9));
  FOptics Major;
  Major.Constraint = AspectRatio_MajorAxisFOV;
  TestTrue(TEXT("the major axis of a wide screen is its width"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, Major, Hd), 15.36, 1e-9));
  TestTrue(TEXT("of a tall one, its height, at the camera's aspect"), FMath::IsNearlyEqual(TextPixels(18, 1, 1500, Major, FIntPoint(1080, 1920)), 20.48, 1e-9));
  X.Fov = 45;
  TestTrue(TEXT("a narrower field of view magnifies"), TextPixels(18, 1, 1500, X, Hd) > 2.4 * 15.36 * 0.99);
  const double Scale = ScaleFor(14, 18, 2000, Y, Small);
  TestTrue(TEXT("the solved scale puts the text at the pixels asked"), FMath::IsNearlyEqual(TextPixels(14, Scale, 2000, Y, Small), 18.0, 1e-9));
  TestTrue(TEXT("and it stays legible exactly to that distance"), FMath::IsNearlyEqual(LegibleTo(14, Scale, 18, Y, Small), 2000.0, 1e-6));

  FSpec Spec;
  FString Why;
  const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
  TestTrue(TEXT("an empty request reads"), ReadSpec(Ask, Spec, Why));
  TestTrue(TEXT("its defaults"), Spec.Component == TEXT("DiegeticHUD") && Spec.Facing == EFacing::Yaw && Spec.ReadDistance == 1500 && Spec.Resolutions.Num() == 2 &&
                                     Spec.Offset == FVector(0, 0, 120) && Spec.DrawSize == FIntPoint::ZeroValue);
  Ask->SetStringField(TEXT("facing"), TEXT("camera"));
  Ask->SetArrayField(TEXT("rotation"), {MakeShared<FJsonValueNumber>(10), MakeShared<FJsonValueNumber>(90), MakeShared<FJsonValueNumber>(0)});
  Ask->SetArrayField(TEXT("drawSize"), {MakeShared<FJsonValueNumber>(400), MakeShared<FJsonValueNumber>(120)});
  TestTrue(TEXT("a full facing, a rotation and a draw size read"), ReadSpec(Ask, Spec, Why) && Spec.Facing == EFacing::Full && Spec.Rotation == FRotator(10, 90, 0) &&
                                                                        Spec.DrawSize == FIntPoint(400, 120));
  Ask->SetStringField(TEXT("facing"), TEXT("sideways"));
  TestFalse(TEXT("an unknown facing is refused"), ReadSpec(Ask, Spec, Why));
  Ask->SetStringField(TEXT("facing"), TEXT("fixed"));
  Ask->SetNumberField(TEXT("readDistance"), 10);
  TestFalse(TEXT("a read distance under 50 cm is refused"), ReadSpec(Ask, Spec, Why));
  Ask->SetNumberField(TEXT("readDistance"), 800);
  Ask->SetArrayField(TEXT("drawSize"), {MakeShared<FJsonValueNumber>(4)});
  TestFalse(TEXT("a draw size that is not two numbers is refused"), ReadSpec(Ask, Spec, Why));
  Ask->RemoveField(TEXT("drawSize"));
  Ask->SetStringField(TEXT("componentName"), TEXT("Bad Name."));
  TestFalse(TEXT("a component name with a dot is refused"), ReadSpec(Ask, Spec, Why));

  Ask->SetStringField(TEXT("componentName"), TEXT("NamePlate"));
  TestTrue(TEXT("a named plate reads"), ReadSpec(Ask, Spec, Why));
  const TSharedPtr<FJsonObject> Recipe = McpDiegetic::Recipe(Spec, FOptics(), 1.25);
  const TArray<TSharedPtr<FJsonValue>> *Vars = nullptr;
  TestTrue(TEXT("the recipe is tagged for its component"), Recipe->GetStringField(TEXT("tag")) == TEXT("DiegeticNamePlate"));
  TestTrue(TEXT("its variables are named for it"), Recipe->TryGetArrayField(TEXT("variables"), Vars) && Vars->Num() == 8 &&
                                                       (*Vars)[0]->AsObject()->GetStringField(TEXT("variableName")) == TEXT("NamePlateReadDistance"));
  // The last says which space the panel draws in (0 world, 1 screen): the fade picks the tint or the render opacity by it.
  TestTrue(TEXT("a world panel's space is 0"), Vars && Vars->Num() == 8 &&
                                                   (*Vars)[7]->AsObject()->GetStringField(TEXT("variableName")) == TEXT("NamePlateSpace") &&
                                                   (*Vars)[7]->AsObject()->GetStringField(TEXT("defaultValue")) == TEXT("0"));
  Spec.bScreen = true;
  const TSharedPtr<FJsonObject> Screen = McpDiegetic::Recipe(Spec, FOptics(), 1.0);
  TestTrue(TEXT("a screen panel's space is 1"), Screen->TryGetArrayField(TEXT("variables"), Vars) && Vars->Num() == 8 &&
                                                    (*Vars)[7]->AsObject()->GetStringField(TEXT("defaultValue")) == TEXT("1"));
  return true;
}
#endif
