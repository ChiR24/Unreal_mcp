// Copyright (c) 2025 EngineWire Contributors

#include "Domains/LookDev/McpLookDev.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookDevRequestTest, "EngineWire.LookDev.Request", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLookDevCoverageTest, "EngineWire.LookDev.Coverage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpLookDevRequestTests {
TSharedPtr<FJsonObject> With(const TCHAR *Field, const TSharedPtr<FJsonValue> &Value) {
  const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
  Payload->SetField(Field, Value);
  return Payload;
}
TSharedPtr<FJsonValue> Angles(const TArray<double> &Values) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const double V : Values) {
    Out.Add(MakeShared<FJsonValueNumber>(V));
  }
  return MakeShared<FJsonValueArray>(Out);
}
} // namespace McpLookDevRequestTests

// The request's checks: whole numbers and the proof's numbers within their range (refused, not clamped), light angles
// at most MaxAngles and each once, the proof frames' folder held to the project, and the instance's default name as
// compile makes it (audit_measured_material's default follows it).
bool FMcpLookDevRequestTest::RunTest(const FString &) {
  using namespace McpLookDev;
  using namespace McpLookDev::Request;
  using McpLookDevRequestTests::Angles;
  using McpLookDevRequestTests::With;
  FString Why, Code;
  int32 Size = 256;
  TestTrue(TEXT("frameSize left out keeps its default"), ReadWhole(MakeShared<FJsonObject>(), TEXT("frameSize"), 64, 1024, Size, Why) && Size == 256);
  TestTrue(TEXT("frameSize 512 reads"), ReadWhole(With(TEXT("frameSize"), MakeShared<FJsonValueNumber>(512)), TEXT("frameSize"), 64, 1024, Size, Why) && Size == 512);
  for (const double Bad : {32.0, 2048.0, 100.5}) {
    int32 Kept = 256;
    TestFalse(FString::Printf(TEXT("frameSize %g is refused, not clamped"), Bad),
              ReadWhole(With(TEXT("frameSize"), MakeShared<FJsonValueNumber>(Bad)), TEXT("frameSize"), 64, 1024, Kept, Why));
  }
  int32 Iterations = 60;
  TestFalse(TEXT("maxIterations 0 is refused"), ReadWhole(With(TEXT("maxIterations"), MakeShared<FJsonValueNumber>(0)), TEXT("maxIterations"), 1, 500, Iterations, Why));
  TestTrue(TEXT("the refusal names the range"), Why == TEXT("maxIterations: a whole number from 1 to 500"));
  // Light angles: each a frame fitted or drawn, so at most MaxAngles of them, each once, each finite in 1 to 160.
  TArray<double> Read;
  TestTrue(TEXT("three distinct angles read"), ReadAngles(With(TEXT("trainLightAngles"), Angles({10, 45, 80})), TEXT("trainLightAngles"), Read, Why) && Read.Num() == 3);
  TArray<double> Many;
  for (int32 I = 0; I <= MaxAngles; ++I) {
    Many.Add(5 + I);
  }
  TestFalse(TEXT("one angle past MaxAngles is refused"), ReadAngles(With(TEXT("heldOutLightAngles"), Angles(Many)), TEXT("heldOutLightAngles"), Read, Why));
  TestTrue(TEXT("the refusal names the limit"), Why.Contains(FString::Printf(TEXT("at most %d"), MaxAngles)));
  TestFalse(TEXT("an angle given twice is refused"), ReadAngles(With(TEXT("heldOutLightAngles"), Angles({20, 30, 20})), TEXT("heldOutLightAngles"), Read, Why));
  TestFalse(TEXT("an empty list is refused"), ReadAngles(With(TEXT("heldOutLightAngles"), Angles({})), TEXT("heldOutLightAngles"), Read, Why));
  TestFalse(TEXT("a NaN angle is refused"), ReadAngles(With(TEXT("heldOutLightAngles"), Angles({std::numeric_limits<double>::quiet_NaN()})), TEXT("heldOutLightAngles"), Read, Why));
  // The proof's numbers: defaults kept, each refused outside its range, an infinite one too.
  FJudgeOptions Judge;
  TestTrue(TEXT("the proof's defaults"), ReadJudge(MakeShared<FJsonObject>(), Judge, Why, Code) && Judge.Threshold < 0 && Judge.Tolerance == 0.1 && Judge.Angles.Num() == 4);
  const TPair<const TCHAR *, double> Bad[] = {{TEXT("flipThreshold"), 1.5}, {TEXT("flipThreshold"), -0.5}, {TEXT("exposureTolerance"), 10.0}, {TEXT("tau"), 0.0},
                                              {TEXT("tau"), std::numeric_limits<double>::infinity()}, {TEXT("frameSize"), 2048.0}};
  for (const TPair<const TCHAR *, double> &One : Bad) {
    FJudgeOptions Refused;
    TestFalse(FString::Printf(TEXT("%s %g is refused"), One.Key, One.Value), ReadJudge(With(One.Key, MakeShared<FJsonValueNumber>(One.Value)), Refused, Why, Code));
    TestEqual(FString::Printf(TEXT("%s %g: INVALID_ARGUMENT"), One.Key, One.Value), Code, FString(TEXT("INVALID_ARGUMENT")));
  }
  TestTrue(TEXT("flipThreshold 0 reads"), ReadJudge(With(TEXT("flipThreshold"), MakeShared<FJsonValueNumber>(0)), Judge, Why, Code) && Judge.Threshold == 0);
  FString Dir;
  TestTrue(TEXT("no framesDir writes no frames"), ReadFramesDir(MakeShared<FJsonObject>(), Dir, Why, Code) && Dir.IsEmpty());
  const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
  TestTrue(TEXT("a project-relative framesDir resolves inside the project"),
           ReadFramesDir(With(TEXT("framesDir"), MakeShared<FJsonValueString>(TEXT("Saved/MCPTest/LookDevFrames"))), Dir, Why, Code) && FPaths::IsUnderDirectory(Dir, Project));
  const FString Outside = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("../Outside"));
  TestTrue(TEXT("a framesDir outside the project is refused"), !ReadFramesDir(With(TEXT("framesDir"), MakeShared<FJsonValueString>(Outside)), Dir, Why, Code) && Code == TEXT("SECURITY_VIOLATION"));
  TestEqual(TEXT("the default instance: - as _, as compile names it"), SlabInstancePackage(TEXT("gold-metallic-paint")), FString(TEXT("/Game/EngineWire/LookDev/MI_Measured_gold_metallic_paint")));
  return true;
}

// What a measurement covers: a frame with no measured sample is refused, not scored as zero error; the error is the RMS
// over the frames measured; a cost that is not finite (samples too large for tau) is no fit; and a file of another size
// is refused before it is read.
bool FMcpLookDevCoverageTest::RunTest(const FString &) {
  using namespace McpLookDev;
  FSlab Matte;
  Matte.Diffuse = FVector3d(0.5, 0.4, 0.3);
  // Measured only where the light and the view are at most 60 degrees apart (theta_d up to 30).
  FMerl Narrow;
  Narrow.Tabulate([&Matte](const FVector3d &L, const FVector3d &V) { return (L | V) >= FMath::Cos(FMath::DegreesToRadians(60.0)) ? EvalSlab(Matte, L, V) : FVector3d(-1); },
                  TEXT("narrow"));
  FString Why;
  TestTrue(TEXT("a frame at 15 degrees is measured"), FramesMeasured(Narrow, {15}, 0.001, TEXT("heldOutLightAngles"), Why));
  TestFalse(TEXT("a frame at 120 degrees holds no sample"), FramesMeasured(Narrow, {15, 120}, 0.001, TEXT("heldOutLightAngles"), Why));
  TestTrue(TEXT("the refusal names the angle"), Why.Contains(TEXT("120")));
  FSlab Off = Matte;
  Off.Diffuse = FVector3d(0.3);
  int32 Alone = 0, Both = 0;
  const double ErrorAlone = McpLookDev::Error(Narrow, Off, {15}, 0.001, FShading(), &Alone), ErrorBoth = McpLookDev::Error(Narrow, Off, {15, 120}, 0.001, FShading(), &Both);
  TestTrue(FString::Printf(TEXT("an unmeasured frame neither adds samples nor lowers the RMS (%.5f vs %.5f)"), ErrorAlone, ErrorBoth),
           Alone > 0 && Alone == Both && FMath::Abs(ErrorAlone - ErrorBoth) < 1e-12 && ErrorAlone > 0);
  int32 None = -1;
  TestTrue(TEXT("no measured frame: no samples"), McpLookDev::Error(Narrow, Off, {120}, 0.001, FShading(), &None) == 0 && None == 0);
  // Samples near the largest double: finite in the file, not once compressed at the least tau.
  FMerl Huge;
  Huge.Tabulate([](const FVector3d &, const FVector3d &) { return FVector3d(1e305); }, TEXT("huge"));
  TestFalse(TEXT("compressed samples that overflow are refused"), FramesMeasured(Huge, {25}, 0.00001, TEXT("trainLightAngles"), Why));
  FFitOptions Options;
  Options.Tau = 0.00001;
  Options.MaxIterations = 2;
  FFitReport Report;
  TestFalse(TEXT("a fit whose cost is not finite is refused"), Fit(Huge, Options, Report, Why));
  TestTrue(TEXT("and says so"), Why.Contains(TEXT("not a finite number")));
  // A file of another size: refused as no MERL file before it is read.
  const FString Short = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("MCPTest/LookDevShort.binary"));
  TArray<uint8> Bytes;
  Bytes.SetNumZeroed(4096);
  if (TestTrue(TEXT("a short file written"), FFileHelper::SaveArrayToFile(Bytes, *Short))) {
    FMerl Loaded;
    TestFalse(TEXT("a file of another size is no measurement"), Loaded.Load(Short, Why));
    TestTrue(TEXT("refused as no MERL file"), Why.Contains(TEXT("is not a MERL BRDF")));
    IFileManager::Get().Delete(*Short);
  }
  return true;
}
#endif
