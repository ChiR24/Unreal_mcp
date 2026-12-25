// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Toon/McpToonLook.h"
#include "Domains/Toon/McpToonLookTruth.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/StaticMeshComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/Scene.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Testing/McpIsolatedTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpToonLookTest, "EngineWire.Toon.Quantize", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpToonRequestTest, "EngineWire.Toon.Request", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpToonUndoTest, "EngineWire.Toon.Undo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Lloyd-Max against known answers: a uniform density's optimal quantiser is uniform (levels at the cell midpoints, error
// width^2 / 12 per cell); three separated clusters are found exactly; the mean is kept; repeated values still fill every
// band they can. Otsu splits a bimodal set
// in the middle of the gap between its modes. The audit's outline and exposure measures report no samples as such.
bool FMcpToonLookTest::RunTest(const FString &) {
  using namespace McpToonLook;
  TArray<float> Uniform;
  for (int32 I = 0; I < 40000; ++I) {
    Uniform.Add(-4.f + 8.f * (I + 0.5f) / 40000.f);
  }
  const FQuantizer U = LloydMax(Uniform, 4);
  TestEqual(TEXT("four levels"), U.Levels.Num(), 4);
  TestTrue(TEXT("uniform levels at -3, -1, 1, 3"), FMath::Abs(U.Levels[0] + 3) < 0.01 && FMath::Abs(U.Levels[1] + 1) < 0.01 && FMath::Abs(U.Levels[2] - 1) < 0.01 &&
                                                      FMath::Abs(U.Levels[3] - 3) < 0.01);
  TestTrue(TEXT("uniform thresholds at -2, 0, 2"), FMath::Abs(U.Thresholds[0] + 2) < 0.01 && FMath::Abs(U.Thresholds[1]) < 0.01 && FMath::Abs(U.Thresholds[2] - 2) < 0.01);
  TestTrue(TEXT("uniform distortion width^2 / 12"), FMath::Abs(U.Distortion - 4.0 / 12.0) < 0.005);
  TestTrue(TEXT("mean kept"), FMath::Abs(U.MeanOut - U.MeanIn) < 1e-6);

  TArray<float> Clusters;
  for (int32 I = 0; I < 3000; ++I) {
    Clusters.Add((I % 3 == 0 ? -5.f : I % 3 == 1 ? 0.f : 2.f) + 0.01f * ((I * 7919) % 11 - 5));
  }
  const FQuantizer C = LloydMax(Clusters, 3);
  TestTrue(TEXT("clusters found"), FMath::Abs(C.Levels[0] + 5) < 0.02 && FMath::Abs(C.Levels[1]) < 0.02 && FMath::Abs(C.Levels[2] - 2) < 0.02);
  TestTrue(TEXT("each a third"), FMath::Abs(C.Shares[0] - 1.0 / 3) < 0.01 && FMath::Abs(C.Shares[2] - 1.0 / 3) < 0.01);
  // The error left is the clusters' own spread: the mean square of 0.01 * (k - 5) over k = 0..10, 0.001.
  TestTrue(TEXT("clusters: only their own spread is left"), FMath::Abs(C.Distortion - 0.001) < 0.0001);
  const FQuantizer One = LloydMax(Clusters, 1);
  TestTrue(TEXT("one band is the mean"), One.Levels.Num() == 1 && FMath::Abs(One.Levels[0] - One.MeanIn) < 1e-6 && One.Thresholds.Num() == 0);
  TestEqual(TEXT("nothing to quantise"), LloydMax(TArray<float>(), 3).Levels.Num(), 0);
  // Repeated values seed two equal levels, leaving a cell empty: it is given the upper part of a cell holding two values.
  const FQuantizer Repeated = LloydMax({0.f, 0.f, 1.f, 2.f}, 3);
  TestTrue(TEXT("repeated values: each distinct value its own band"), Repeated.Levels.Num() == 3 && Repeated.Levels[0] == 0.0 && Repeated.Levels[1] == 1.0 &&
                                                                            Repeated.Levels[2] == 2.0 && Repeated.Distortion < 1e-12);
  TestTrue(TEXT("repeated values: shares one half, a quarter, a quarter"), Repeated.Shares[0] == 0.5 && Repeated.Shares[1] == 0.25 && Repeated.Shares[2] == 0.25);
  TestEqual(TEXT("repeated values: three distinct"), Repeated.Distinct, 3);
  const FQuantizer Two = LloydMax({0.f, 0.f, 0.f, 1.f}, 3);
  TestTrue(TEXT("two distinct values in three bands: one band empty, at the lowest level"),
           Two.Distinct == 2 && Two.Shares[0] == 0.0 && Two.Shares[1] == 0.75 && Two.Shares[2] == 0.25 && Two.Levels[0] == 0.0 && Two.Levels[2] == 1.0);

  TArray<float> Bimodal;
  for (int32 I = 0; I < 1000; ++I) {
    Bimodal.Add(I < 900 ? -5.f + 0.2f * (I % 10) / 10.f : -1.f + 0.4f * (I % 10) / 10.f);
  }
  const double T = Otsu(Bimodal);
  // The modes end at -4.82 and begin at -1: the split is the middle of the gap, about -2.91.
  TestTrue(TEXT("Otsu splits in the middle of the gap"), FMath::Abs(T + 2.91) < 0.05);
  TestEqual(TEXT("Otsu of one value is that value"), Otsu(TArray<float>{2.f, 2.f}), 2.0);
  // One strength of edge above the flat surface: the depth threshold falls between the noise floor and it, below every edge.
  FProbe Flat;
  Flat.Surface.Init(true, 100);
  TArray<float> Term;
  Term.Init(0.f, 90);
  Term.Append(TArray<float>{0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f});
  const double Edge = EdgeThreshold(Flat, Term);
  TestTrue(TEXT("one edge strength: split between the floor and it"), Edge > 1e-4 && Edge < 0.5);

  // The audit's measures, each on its own samples: a close view of one folded mesh has folds outlined and no silhouette,
  // which still measures the outline's precision and width; a log-average over no pixel is 0, no measurement.
  FTruth Folds;
  Folds.Silhouette.Init(false, 64);
  Folds.Any.Init(false, 64);
  TArray<bool> Ink;
  Ink.Init(false, 64);
  for (int32 Y = 0; Y < 8; ++Y) {
    Folds.Any[Y * 8 + 4] = Ink[Y * 8 + 4] = true;
  }
  const FOutlineScore O = ScoreOutline(Folds, Ink, FIntPoint(8, 8), 1.0);
  TestEqual(TEXT("no silhouette: recall has no sample"), O.Silhouettes, 0);
  TestTrue(TEXT("the fold outlined: precision and width measured"), O.Drawn == 8 && O.Covered == 8 && O.Precision == 1.0 && O.Width == 1.0);
  TArray<FLinearColor> Grey;
  Grey.Init(FLinearColor(0.5f, 0.5f, 0.5f), 64);
  TArray<bool> Everywhere;
  Everywhere.Init(true, 64);
  TestEqual(TEXT("a log-average over no pixel is no measurement"), LogAverage(Grey, Everywhere), 0.0);
  TestTrue(TEXT("a log-average over pixels is one"), LogAverage(Grey, Ink) > 0.0);
  return true;
}
// The request's ranges, refused rather than drawn with (a threshold given below 0 would read as Otsu's or the fold's own;
// a whole number is not truncated, a field of view not clamped), what may show in a view, and one look on a volume: compiling a look under a new name takes the earlier one off, other blendables stay.
bool FMcpToonRequestTest::RunTest(const FString &) {
  using namespace McpToonLook;
  const auto With = [](const TCHAR *Field, double Value) {
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetNumberField(Field, Value);
    return Payload;
  };
  FSpec Spec;
  FString Why;
  TestTrue(TEXT("no thresholds: Otsu's and the fold's"), ReadSpec(MakeShared<FJsonObject>(), Spec, Why) && Spec.DepthThreshold < 0 && Spec.NormalThreshold < 0);
  TestTrue(TEXT("normalThreshold 0.3 reads"), ReadSpec(With(TEXT("normalThreshold"), 0.3), Spec, Why) && Spec.NormalThreshold == 0.3);
  TestFalse(TEXT("depthThreshold -1 is refused"), ReadSpec(With(TEXT("depthThreshold"), -1), Spec, Why));
  TestFalse(TEXT("normalThreshold 2.5 is refused"), ReadSpec(With(TEXT("normalThreshold"), 2.5), Spec, Why));
  TestFalse(TEXT("bands 2.5 is refused, not truncated"), ReadSpec(With(TEXT("bands"), 2.5), Spec, Why));
  TestFalse(TEXT("bands 7 is refused"), ReadSpec(With(TEXT("bands"), 7), Spec, Why));
  TestFalse(TEXT("fieldOfView 200 is refused, not clamped"), ReadSpec(With(TEXT("fieldOfView"), 200), Spec, Why));
  TestTrue(TEXT("fieldOfView 45 reads and is kept"), ReadSpec(With(TEXT("fieldOfView"), 45), Spec, Why) && Spec.bFov && Spec.Fov == 45.0);
  const TSharedPtr<FJsonObject> Ink = MakeShared<FJsonObject>();
  Ink->SetArrayField(TEXT("outlineColor"), {MakeShared<FJsonValueNumber>(-1), MakeShared<FJsonValueNumber>(0), MakeShared<FJsonValueNumber>(0)});
  TestFalse(TEXT("a negative outlineColor is refused"), ReadSpec(Ink, Spec, Why));
  FAuditLimits Limits;
  TestTrue(TEXT("audit limits default"), ReadAuditLimits(MakeShared<FJsonObject>(), Limits, Why) && Limits.MinRecall == 0.9);
  for (const TCHAR *Field : {TEXT("minBandShare"), TEXT("flatness"), TEXT("minRecall"), TEXT("minPrecision"), TEXT("lookThreshold"), TEXT("lookRegionShare")}) {
    FAuditLimits Bad;
    TestFalse(FString::Printf(TEXT("%s 1.5 is refused"), Field), ReadAuditLimits(With(Field, 1.5), Bad, Why));
  }
  TestFalse(TEXT("lookThreshold 0 is refused (the look store would read it as 0.05)"), ReadAuditLimits(With(TEXT("lookThreshold"), 0), Limits, Why));
  TestTrue(TEXT("lookThreshold 0.02 reads"), ReadAuditLimits(With(TEXT("lookThreshold"), 0.02), Limits, Why));
  TestTrue(TEXT("no keep fields read"), ReadKeep(MakeShared<FJsonObject>(), Why));
  TestFalse(TEXT("lookWidth 63 is refused"), ReadKeep(With(TEXT("lookWidth"), 63), Why));
  TestFalse(TEXT("lookWidth 100.5 is refused"), ReadKeep(With(TEXT("lookWidth"), 100.5), Why));
  TestFalse(TEXT("playTestHoldSeconds 0.1 is refused, not clamped"), ReadKeep(With(TEXT("playTestHoldSeconds"), 0.1), Why));
  TestFalse(TEXT("keepLook 5 is refused"), ReadKeep(With(TEXT("keepLook"), 5), Why));
  const TSharedPtr<FJsonObject> Source = MakeShared<FJsonObject>();
  Source->SetStringField(TEXT("lookSource"), TEXT("raw"));
  TestFalse(TEXT("lookSource raw is refused"), ReadKeep(Source, Why));

  // What may show in the view: a 90-degree view down +X at 320x184.
  FView View;
  View.Location = FVector::ZeroVector;
  View.Rotation = FRotator::ZeroRotator;
  const auto Sphere = [](double X, double Y, double Z) { return FBoxSphereBounds(FVector(X, Y, Z), FVector(10.0), 10.0); };
  TestTrue(TEXT("ahead is in view"), InView(View, Sphere(1000, 0, 0)));
  TestFalse(TEXT("behind is not"), InView(View, Sphere(-1000, 0, 0)));
  TestTrue(TEXT("a sphere across the side plane is in view"), InView(View, Sphere(1000, 1010, 0)));
  TestFalse(TEXT("beyond the side plane is not"), InView(View, Sphere(1000, 1100, 0)));
  TestTrue(TEXT("across the top plane (575 at 1000 ahead) is in view"), InView(View, Sphere(1000, 0, 580)));
  TestFalse(TEXT("above the top plane is not"), InView(View, Sphere(1000, 0, 600)));
  // The look's material by its name, in a scratch package of its own; an instance of another material stays on.
  UPackage *Scratch = CreatePackage(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(TEXT("/Temp/McpToonRequestTest"))).ToString());
  Scratch->SetFlags(RF_Transient);
  UMaterial *Look = NewObject<UMaterial>(Scratch, TEXT("M_ToonLook"), RF_Transient);
  UMaterial *Other = NewObject<UMaterial>(Scratch, TEXT("M_Other"), RF_Transient);
  const auto InstanceOf = [Scratch](UMaterial *Parent) {
    UMaterialInstanceConstant *Mi = NewObject<UMaterialInstanceConstant>(Scratch, NAME_None, RF_Transient);
    Mi->Parent = Parent;
    return Mi;
  };
  UMaterialInstanceConstant *Earlier = InstanceOf(Look), *Kept = InstanceOf(Look), *Grade = InstanceOf(Other);
  FWeightedBlendables Blendables;
  Blendables.Array = {FWeightedBlendable(1.f, Earlier), FWeightedBlendable(0.5f, Grade)};
  KeepOnlyLook(Blendables, Kept);
  TestTrue(TEXT("the earlier look is taken off, the new one on at weight 1"), Blendables.Array.Num() == 2 && Blendables.Array[1].Object == Kept && Blendables.Array[1].Weight == 1.f);
  TestTrue(TEXT("another material's blendable stays"), Blendables.Array[0].Object == Grade && Blendables.Array[0].Weight == 0.5f);
  Blendables.Array[1].Weight = 0.f;
  KeepOnlyLook(Blendables, Kept);
  TestTrue(TEXT("the same look again: one entry, weight 1"), Blendables.Array.Num() == 2 && Blendables.Array[1].Weight == 1.f);
  for (UObject *Object : TArray<UObject *>{Earlier, Kept, Grade, Look, Other}) {
    Object->MarkAsGarbage();
  }
  Scratch->MarkAsGarbage();
  return true;
}

// A compiled look says that undo takes it back, and one undo does: the level draws what it drew before. The instance the look
// is kept as, made and saved by the call, stays: recorded in the step, undo left it dead over its file, and the next compile
// of that name was refused.
bool FMcpToonUndoTest::RunTest(const FString &) {
  if (!McpRequireIsolatedTest(*this)) return false;
  using namespace McpToonLook;
  if (!FApp::CanEverRender()) {
    AddInfo(TEXT("This editor does not render (-nullrhi): a look is solved from a frame, so nothing is checked."));
    return true;
  }
  UEngineWireSubsystem *Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
  UWorld *World = McpHandlerUtils::GetEditorWorld();
  UStaticMesh *Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
  if (!TestNotNull(TEXT("the subsystem"), Bridge) || !TestNotNull(TEXT("an editor level"), World) || !TestNotNull(TEXT("a cube"), Mesh)) {
    return false;
  }
  const bool bWasDirty = World->GetOutermost()->IsDirty();
  const FString Name = TEXT("Undo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
  TArray<FString> Made; // the look's instance first: it uses the two shared materials
  for (const FString &Package : LookPackages(Name)) {
    if (!FPackageName::DoesPackageExist(Package)) {
      Made.Insert(Package, 0);
    }
  }
  const auto Drawn = [World]() {
    bool bMade = false;
    const APostProcessVolume *Volume = FindVolume(*World, false, bMade);
    return Volume ? InstanceOn(*Volume) : nullptr;
  };
  const UMaterialInstanceConstant *Before = Drawn();
  // A lit cube by itself, far over whatever the open level holds.
  AStaticMeshActor *Cube = World->SpawnActor<AStaticMeshActor>(FVector(0, 0, 200000), FRotator::ZeroRotator);
  ADirectionalLight *Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 200000), FRotator(-50, 60, 0));
  if (TestTrue(TEXT("a cube and a sun"), Cube && Sun)) {
    Cube->SetMobility(EComponentMobility::Movable);
    Cube->GetStaticMeshComponent()->SetStaticMesh(Mesh);
    Cube->SetActorScale3D(FVector(4));
    const auto Triple = [](double X, double Y, double Z) {
      return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(X), MakeShared<FJsonValueNumber>(Y), MakeShared<FJsonValueNumber>(Z)};
    };
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("subAction"), TEXT("compile_toon_look"));
    Payload->SetStringField(TEXT("name"), Name);
    Payload->SetBoolField(TEXT("keepLook"), false);
    Payload->SetArrayField(TEXT("viewLocation"), Triple(-600, -600, 200400));
    Payload->SetArrayField(TEXT("viewRotation"), Triple(-25, 45, 0));
    const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("toon-undo"), [&]() { McpToonHandlers::HandleToonLook(*Bridge, TEXT("toon-undo"), Payload, nullptr); }, false);
    if (TestTrue(FString::Printf(TEXT("the look is compiled (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result.IsValid())) {
      const TSharedPtr<FJsonObject> *Undo = nullptr;
      TestTrue(TEXT("its reply says that undo takes it back"), Reply.Result->TryGetObjectField(TEXT("undo"), Undo) && (*Undo)->GetBoolField(TEXT("undoable")));
      TestTrue(TEXT("the level draws it"), Drawn() && Drawn() != Before);
      TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
      TestTrue(TEXT("and the level draws what it drew before"), Drawn() == Before);
      FString Why, Code;
      TestTrue(FString::Printf(TEXT("a look of that name can be compiled again (%s)"), *Why), KeptInstanceFree(Name, Why, Code));
    }
  }
  for (AActor *Actor : TArray<AActor *>{Cube, Sun}) {
    if (Actor) {
      World->EditorDestroyActor(Actor, false);
    }
  }
  GEditor->ResetTransaction(FText::FromString(TEXT("toon look undo test")));
  for (const FString &Package : Made) {
    McpSafeOperations::McpDeleteAssetAndFile(Package);
  }
  World->GetOutermost()->SetDirtyFlag(bWasDirty);
  return true;
}
#endif
