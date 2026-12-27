#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE && WITH_DEV_AUTOMATION_TESTS

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"

#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/FrameRate.h"
#if MCP_HAS_MOVIE_RENDER_GRAPH && MCP_HAS_MOVIE_GRAPH_SET_CVAR_NODE && MCP_HAS_MRQ_ADD_OR_UPDATE_CONSOLE_VARIABLE
#include "Graph/MovieGraphConfig.h"
#include "Graph/Nodes/MovieGraphSetCVarValueNode.h"
#include "MoviePipelineConsoleVariableSetting.h"
#include "MoviePipelineQueue.h"
#include "Testing/McpIsolatedTest.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMovieRenderGraphTest,
    "EngineWire.Sequence.MovieRender.GraphConsoleVariables",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A job compiled into a render graph keeps its console variables: each in a node of its own up to UE 5.8, all in one from 5.9.
bool FMcpMovieRenderGraphTest::RunTest(const FString &Parameters) {
  using namespace McpSequenceMovieRender;
  if (!McpRequireIsolatedTest(*this))
    return false;
  UMoviePipelineQueue *Queue = NewObject<UMoviePipelineQueue>(GetTransientPackage());
  UMoviePipelineExecutorJob *Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
  Job->UserData = FString(RenderJobIdPrefix) + TEXT("GraphConsoleVariables");
  EnsureEssentialSettings(Job);
  FString Message, Code;
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, Message, Code);
  auto *CVars = CastChecked<UMoviePipelineConsoleVariableSetting>(
      Config->FindOrAddSettingByClass(UMoviePipelineConsoleVariableSetting::StaticClass(), true));
  const TMap<FString, float> Asked = {{TEXT("r.MotionBlurQuality"), 3.f}, {TEXT("r.ViewDistanceScale"), 2.5f}};
  for (const TPair<FString, float> &Each : Asked)
    CVars->AddOrUpdateConsoleVariable(Each.Key, Each.Value);
  TestTrue(FString::Printf(TEXT("the job compiles into a graph (%s)"), *Message), CompileRenderGraph(Job, Message, Code));
  TMap<FString, float> Found;
  if (const UMovieGraphConfig *Graph = Job->GetGraphPreset()) {
    for (const TObjectPtr<UMovieGraphNode> &Node : Graph->GetNodes()) {
      const UMovieGraphSetCVarValueNode *Set = Cast<UMovieGraphSetCVarValueNode>(Node.Get());
      if (!Set)
        continue;
#if MCP_HAS_MOVIE_GRAPH_CVAR_LIST
      for (const TPair<FString, float> &Each : Set->GetConsoleVariableValues())
        Found.Add(Each.Key, Each.Value);
#else
      Found.Add(Set->Name, Set->Value);
#endif
    }
  }
  TestTrue(TEXT("with both console variables as asked"), Found.OrderIndependentCompareEqual(Asked));
  FString Left;
  Job->SetGraphPreset(nullptr);
  TestTrue(TEXT("and its graph is deleted again"), DeleteCompiledGraph(Job, Left));
  return true;
}
#endif

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMovieRenderFileNameFormatTest,
    "EngineWire.Sequence.MovieRender.FileNameFormatSecurity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMovieRenderFileNameFormatTest::RunTest(const FString &Parameters) {
  FString Error;
  TestTrue(TEXT("MRQ tokens remain valid"),
           McpSequenceMovieRender::ValidateFileNameFormat(
               TEXT("{sequence_name}_{frame_number}"), Error));
  TestTrue(TEXT("Normal filename characters remain valid"),
           McpSequenceMovieRender::ValidateFileNameFormat(
               TEXT("Shot 01-final.v2"), Error));
  TestFalse(TEXT("Traversal is rejected"),
            McpSequenceMovieRender::ValidateFileNameFormat(
                TEXT("../escaped"), Error));
  TestFalse(TEXT("Forward-slash paths are rejected"),
            McpSequenceMovieRender::ValidateFileNameFormat(
                TEXT("nested/output"), Error));
  TestFalse(TEXT("Backslash paths are rejected"),
            McpSequenceMovieRender::ValidateFileNameFormat(
                TEXT("nested\\output"), Error));
  TestFalse(TEXT("Drive-qualified paths are rejected"),
            McpSequenceMovieRender::ValidateFileNameFormat(
                TEXT("C:output"), Error));
  TestFalse(TEXT("Directory-expanding tokens are rejected"),
            McpSequenceMovieRender::ValidateFileNameFormat(
                TEXT("{project_dir}"), Error));
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMovieRenderValidationTest,
    "EngineWire.Sequence.MovieRender.RequestValidation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMovieRenderValidationTest::RunTest(const FString &Parameters) {
  FString Error;
  TestTrue(TEXT("Simple render job names remain valid"),
           McpSequenceMovieRender::ValidateRenderJobName(
               TEXT("sequence automation Final.v2"), Error));
  TestFalse(TEXT("Job-name traversal is rejected"),
            McpSequenceMovieRender::ValidateRenderJobName(
                TEXT("../escaped"), Error));
  TestFalse(TEXT("Job-name format tokens are rejected"),
            McpSequenceMovieRender::ValidateRenderJobName(
                TEXT("{project_dir}"), Error));

  TSharedPtr<FJsonObject> NumericRate = MakeShared<FJsonObject>();
  NumericRate->SetNumberField(TEXT("frameRate"), 23.976);
  FString Code;
  TestTrue(TEXT("Numeric frame rates match the public schema"),
           McpSequenceMovieRender::ValidateOutputSettingsPayload(
               NumericRate, Error, Code));

  TSharedPtr<FJsonObject> InvalidRate = MakeShared<FJsonObject>();
  InvalidRate->SetNumberField(TEXT("frameRate"), 0.0);
  TestFalse(TEXT("Non-positive numeric frame rates are rejected"),
            McpSequenceMovieRender::ValidateOutputSettingsPayload(
                InvalidRate, Error, Code));
  TestEqual(TEXT("Invalid frame-rate error code"), Code,
            FString(TEXT("INVALID_FRAME_RATE")));
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMcpMovieRenderFrameAccountingTest,
    "EngineWire.Sequence.MovieRender.FrameAccounting",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMovieRenderFrameAccountingTest::RunTest(
    const FString &Parameters) {
  const FFrameRate TickResolution(24000, 1);
  TestEqual(
      TEXT("Sequence tick ranges convert to effective output frames"),
      McpSequenceMovieRender::CalculateMovieRenderFrameCount(
          24000, TickResolution, TickResolution, FFrameRate(24, 1)),
      int64(24));
  TestEqual(
      TEXT("Custom display ranges pass through tick resolution"),
      McpSequenceMovieRender::CalculateMovieRenderFrameCount(
          24, FFrameRate(24, 1), TickResolution, FFrameRate(48, 1)),
      int64(48));
  TestEqual(
      TEXT("Unrepresentable intermediate tick spans are rejected"),
      McpSequenceMovieRender::CalculateMovieRenderFrameCount(
          10000, FFrameRate(1, 1), FFrameRate(1000000, 1),
          FFrameRate(1, 1)),
      MAX_int64);
  TestTrue(
      TEXT("Effective frame rate at the configured ceiling is accepted"),
      McpSequenceMovieRender::IsMovieRenderEffectiveFrameRateAllowed(
          FFrameRate(240, 1), 240));
  TestFalse(
      TEXT("Effective frame rate above the configured ceiling is rejected"),
      McpSequenceMovieRender::IsMovieRenderEffectiveFrameRateAllowed(
          FFrameRate(241, 1), 240));
  return true;
}

#endif
