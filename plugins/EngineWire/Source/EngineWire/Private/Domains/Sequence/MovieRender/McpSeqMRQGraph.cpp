// Copyright (c) 2025 EngineWire Contributors
//
// A render job that renders through the Movie Render Graph (create_render_job renderGraph): the job keeps its settings
// as every other job does, set by the same configure_* actions, and each time it is queued or started they are
// compiled into a graph asset of its own, /Game/EngineWire/RenderGraphs/MRG_<job id>, which the job renders from.
// The graph is the engine's own default shape: Globals carries the global output settings (and warm-up, sampling and
// console variable nodes as the settings ask); one branch, "Beauty", runs a render layer, the deferred renderer and the
// frame outputs. A setting the graph has no node for here is refused by name, never dropped.
#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"

#if MCP_HAS_MOVIE_RENDER_GRAPH
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphNamedResolution.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/Nodes/MovieGraphFileOutputNode.h"
#include "Graph/Nodes/MovieGraphGlobalGameOverrides.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphRenderLayerNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#if MCP_HAS_MOVIE_GRAPH_SAMPLING_NODE
#include "Graph/Nodes/MovieGraphSamplingMethodNode.h"
#endif
#if MCP_HAS_MOVIE_GRAPH_WARMUP_NODE
#include "Graph/Nodes/MovieGraphWarmUpSettingNode.h"
#endif
#if MCP_HAS_MOVIE_GRAPH_SET_CVAR_NODE
#include "Graph/Nodes/MovieGraphSetCVarValueNode.h"
#endif
#include "MoviePipelineAntiAliasingSetting.h"
#include "MoviePipelineConsoleVariableSetting.h"
#include "MoviePipelineDeferredPasses.h"
#include "MoviePipelineGameOverrideSetting.h"
#include "MoviePipelineImageSequenceOutput.h"
#include "MoviePipelineOutputSetting.h"
#include "MoviePipelineQueue.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"
#endif

namespace McpSequenceMovieRender {
#if MCP_HAS_MOVIE_RENDER_GRAPH
namespace {
const TCHAR *const GraphFolder = TEXT("/Game/EngineWire/RenderGraphs");
const TCHAR *const BranchName = TEXT("Beauty");

FString GraphPackageOf(UMoviePipelineExecutorJob *Job) {
  FString Id = GetJobId(Job);
  for (TCHAR &C : Id)
    if (!FChar::IsAlnum(C))
      C = TEXT('_');
  return FString::Printf(TEXT("%s/MRG_%s"), GraphFolder, *Id);
}

// The graph's frame output for a job frame output, by path: the frame output nodes' header pulls in OpenEXR's.
UClass *GraphFrameOutputClass(const UMoviePipelineSetting *Setting) {
  const TCHAR *Name = nullptr;
  if (Setting->IsA<UMoviePipelineImageSequenceOutput_PNG>())
    Name = TEXT("MovieGraphImageSequenceOutputNode_PNG");
  else if (Setting->IsA<UMoviePipelineImageSequenceOutput_JPG>())
    Name = TEXT("MovieGraphImageSequenceOutputNode_JPG");
  else if (Setting->IsA<UMoviePipelineImageSequenceOutput_BMP>())
    Name = TEXT("MovieGraphImageSequenceOutputNode_BMP");
  else if (Setting->GetClass()->GetName() == TEXT("MoviePipelineImageSequenceOutput_EXR"))
    Name = TEXT("MovieGraphImageSequenceOutputNode_EXR");
  return Name ? FSoftClassPath(FString::Printf(TEXT("/Script/MovieRenderPipelineRenderPasses.%s"), Name)).ResolveClass()
              : nullptr;
}

// The job's file name format in the graph's tokens: {render_pass} is the graph's {renderer_sub_name}.
FString GraphFileNameFormat(FString Format) {
  Format.ReplaceInline(TEXT("{render_pass}"), TEXT("{renderer_sub_name}"), ESearchCase::IgnoreCase);
  return Format;
}

// Chains Nodes into the output node's pin Pin, upstream first, by their unnamed pins; OutFailed names an edge refused.
bool Chain(UMovieGraphConfig &Graph, const TArray<UMovieGraphNode *> &Nodes, const FName &Pin, FString &OutFailed) {
  for (int32 I = 0; I < Nodes.Num(); ++I) {
    UMovieGraphNode *To = I + 1 < Nodes.Num() ? Nodes[I + 1] : Graph.GetOutputNode();
    const FName ToPin = I + 1 < Nodes.Num() ? NAME_None : Pin;
    // AddLabeledEdge returns whether the edge broke others, not whether it was made: the pins say that.
    Graph.AddLabeledEdge(Nodes[I], NAME_None, To, ToPin);
    const UMovieGraphPin *FromPin = Nodes[I]->GetOutputPin(NAME_None);
    const UMovieGraphPin *IntoPin = To->GetInputPin(ToPin);
    if (!FromPin || !IntoPin || !IntoPin->GetAllConnectedPins().Contains(FromPin)) {
      OutFailed = FString::Printf(TEXT("%s to %s (pin %s)"), *Nodes[I]->GetClass()->GetName(), *To->GetClass()->GetName(),
                                  *ToPin.ToString());
      return false;
    }
  }
  return true;
}

// Clears the node's property Name and turns its override Override on, where the node has them: what a job compiles to
// carries no default it does not use (the deferred pass's disabled depth and motion vector materials, the image outputs'
// burn-in widget), so the graph refers to nothing outside the job. By reflection, as which nodes carry them varies.
void ClearUnused(UMovieGraphNode &Node, const TCHAR *Name, const TCHAR *Override) {
  if (FProperty *Property = Node.GetClass()->FindPropertyByName(Name))
    Property->ClearValue_InContainer(&Node);
  if (FBoolProperty *Flag = FindFProperty<FBoolProperty>(Node.GetClass(), Override))
    Flag->SetPropertyValue_InContainer(&Node, true);
}

template <typename T> T *NewNode(UMovieGraphConfig &Graph, UClass *Class = T::StaticClass()) {
  return Cast<T>(Graph.CreateNodeByClass(Class));
}

// The graph made fresh in its package (an earlier compile's object is renamed away), with its Beauty branch.
UMovieGraphConfig *NewGraph(const FString &PackagePath) {
  UPackage *Package = CreatePackage(*PackagePath);
  if (!Package)
    return nullptr;
  const FString Name = FPackageName::GetLongPackageAssetName(PackagePath);
  if (UObject *Old = StaticFindObjectFast(UObject::StaticClass(), Package, *Name)) {
    Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
    Old->ClearFlags(RF_Public | RF_Standalone);
    Old->MarkAsGarbage();
  }
  UMovieGraphConfig *Graph =
      NewObject<UMovieGraphConfig>(Package, *Name, RF_Public | RF_Standalone | RF_Transactional);
  if (!Graph)
    return nullptr;
  UMovieGraphInput *Input = Graph->AddInput();
  UMovieGraphOutput *Output = Graph->AddOutput();
  if (!Input || !Output || !Input->SetMemberName(BranchName) || !Output->SetMemberName(BranchName))
    return nullptr;
  // A rename does not reach the input and output nodes' pins on its own; without this their pins keep the first name.
  Graph->GetInputNode()->UpdatePins();
  Graph->GetOutputNode()->UpdatePins();
  return Graph;
}
} // namespace

bool IsCompiledGraphJob(UMoviePipelineExecutorJob *Job) {
  if (!Job || !Job->IsUsingGraphConfiguration())
    return false;
  const UMovieGraphConfig *Graph = Job->GetGraphPreset();
  return Graph && Graph->GetOutermost()->GetName() == GraphPackageOf(Job);
}

FString CompiledGraphPath(UMoviePipelineExecutorJob *Job) {
  const UMovieGraphConfig *Graph = Job && Job->IsUsingGraphConfiguration() ? Job->GetGraphPreset() : nullptr;
  return Graph ? Graph->GetPathName() : FString();
}

bool CompileRenderGraph(UMoviePipelineExecutorJob *Job, FString &OutMessage, FString &OutCode) {
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, OutMessage, OutCode);
  if (!Config)
    return false;
  const UMoviePipelineOutputSetting *Output = Config->FindSetting<UMoviePipelineOutputSetting>();
  if (!Output) {
    OutMessage = TEXT("Movie Render Queue job has no output setting.");
    OutCode = TEXT("MRQ_OUTPUT_UNAVAILABLE");
    return false;
  }
  const FString PackagePath = GraphPackageOf(Job);
  UMovieGraphConfig *Graph = NewGraph(PackagePath);
  if (!Graph) {
    OutMessage = FString::Printf(TEXT("The render graph %s could not be made."), *PackagePath);
    OutCode = TEXT("MRQ_GRAPH_FAILED");
    return false;
  }

  // Globals: where, how large, how fast and which frames.
  UMovieGraphGlobalOutputSettingNode *Globals = NewNode<UMovieGraphGlobalOutputSettingNode>(*Graph);
  Globals->bOverride_OutputDirectory = true;
  Globals->OutputDirectory = Output->OutputDirectory;
  Globals->bOverride_OutputResolution = true;
  Globals->OutputResolution = FMovieGraphNamedResolution(FMovieGraphNamedResolution::CustomEntryName, Output->OutputResolution, FString());
  Globals->bOverride_OutputFrameRate = Output->bUseCustomFrameRate;
  Globals->OutputFrameRate = Output->OutputFrameRate;
  Globals->bOverride_bOverwriteExistingOutput = true;
  Globals->bOverwriteExistingOutput = Output->bOverrideExistingOutput;
  Globals->bOverride_ZeroPadFrameNumbers = true;
  Globals->ZeroPadFrameNumbers = Output->ZeroPadFrameNumbers;
  Globals->bOverride_FrameNumberOffset = true;
  Globals->FrameNumberOffset = Output->FrameNumberOffset;
  Globals->bOverride_HandleFrameCount = true;
  Globals->HandleFrameCount = Output->HandleFrameCount;
  if (Output->bUseCustomPlaybackRange) {
    Globals->bOverride_CustomPlaybackRangeStart = Globals->bOverride_CustomPlaybackRangeEnd = true;
    Globals->CustomPlaybackRangeStart.Type = Globals->CustomPlaybackRangeEnd.Type = EMovieGraphSequenceRangeType::Custom;
    Globals->CustomPlaybackRangeStart.Value = Output->CustomStartFrame;
    Globals->CustomPlaybackRangeEnd.Value = Output->CustomEndFrame;
  }
  TArray<UMovieGraphNode *> GlobalNodes = {Globals};

  // The branch: a render layer, the deferred renderer, then each frame output.
  UMovieGraphRenderLayerNode *Layer = NewNode<UMovieGraphRenderLayerNode>(*Graph);
  Layer->bOverride_LayerName = true;
  Layer->LayerName = TEXT("beauty");
  UMovieGraphDeferredRenderPassNode *Deferred = nullptr;
  TArray<UMovieGraphNode *> Outputs;
  TArray<FString> Unsupported;
  for (UMoviePipelineSetting *Setting : Config->GetUserSettings()) {
    if (!Setting || !Setting->IsEnabled() || Setting == Output)
      continue;
    if (UClass *FrameClass = GraphFrameOutputClass(Setting)) {
      UMovieGraphFileOutputNode *Frames = NewNode<UMovieGraphFileOutputNode>(*Graph, FrameClass);
      if (!Frames) {
        Unsupported.Add(Setting->GetClass()->GetName());
        continue;
      }
      Frames->bOverride_FileNameFormat = true;
      Frames->FileNameFormat = GraphFileNameFormat(Output->FileNameFormat);
      ClearUnused(*Frames, TEXT("BurnInClass"), TEXT("bOverride_BurnInClass"));
      Outputs.Add(Frames);
    } else if (Setting->GetClass() == UMoviePipelineDeferredPassBase::StaticClass()) {
      const UMoviePipelineDeferredPassBase *Pass = CastChecked<UMoviePipelineDeferredPassBase>(Setting);
      const bool bExtraMaterials = Pass->AdditionalPostProcessMaterials.ContainsByPredicate(
          [](const FMoviePipelinePostProcessPass &Material) { return Material.bEnabled; });
      if (!Pass->bRenderMainPass || bExtraMaterials || Deferred) {
        Unsupported.Add(TEXT("a deferred pass with post-process material passes or without its main pass"));
        continue;
      }
      Deferred = NewNode<UMovieGraphDeferredRenderPassNode>(*Graph);
      if (Deferred)
        ClearUnused(*Deferred, TEXT("AdditionalPostProcessMaterials"), TEXT("bOverride_AdditionalPostProcessMaterials"));
    } else if (const UMoviePipelineAntiAliasingSetting *AA = Cast<UMoviePipelineAntiAliasingSetting>(Setting)) {
      // Spatial samples and the method go on the renderer (below); temporal samples and warm-up on Globals.
      if (AA->TemporalSampleCount > 1) {
#if MCP_HAS_MOVIE_GRAPH_SAMPLING_NODE
        UMovieGraphSamplingMethodNode *Sampling = NewNode<UMovieGraphSamplingMethodNode>(*Graph);
        Sampling->bOverride_TemporalSampleCount = true;
        Sampling->TemporalSampleCount = AA->TemporalSampleCount;
        GlobalNodes.Add(Sampling);
#else
        Unsupported.Add(TEXT("temporal samples (this engine's render graph has no sampling node)"));
#endif
      }
      if (AA->EngineWarmUpCount > 0) {
#if MCP_HAS_MOVIE_GRAPH_WARMUP_NODE
        UMovieGraphWarmUpSettingNode *WarmUp = NewNode<UMovieGraphWarmUpSettingNode>(*Graph);
        WarmUp->bOverride_NumWarmUpFrames = true;
        WarmUp->NumWarmUpFrames = AA->EngineWarmUpCount;
        GlobalNodes.Add(WarmUp);
#else
        Unsupported.Add(TEXT("engine warm-up frames (this engine's render graph has no warm-up node)"));
#endif
      }
    } else if (const UMoviePipelineConsoleVariableSetting *CVars = Cast<UMoviePipelineConsoleVariableSetting>(Setting)) {
      if (!CVars->StartConsoleCommands.IsEmpty() || !CVars->EndConsoleCommands.IsEmpty())
        Unsupported.Add(TEXT("start and end console commands"));
      for (const FMoviePipelineConsoleVariableEntry &Entry : CVars->GetConsoleVariables()) {
        if (!Entry.bIsEnabled)
          continue;
#if MCP_HAS_MOVIE_GRAPH_SET_CVAR_NODE
        UMovieGraphSetCVarValueNode *Set = NewNode<UMovieGraphSetCVarValueNode>(*Graph);
        Set->bOverride_Name = Set->bOverride_Value = true;
        Set->Name = Entry.Name;
        Set->Value = Entry.Value;
        GlobalNodes.Add(Set);
#else
        Unsupported.Add(FString::Printf(TEXT("console variable %s (this engine's render graph has no console variable node)"), *Entry.Name));
#endif
      }
    } else if (const UMoviePipelineGameOverrideSetting *Game = Cast<UMoviePipelineGameOverrideSetting>(Setting)) {
#if MCP_HAS_MRQ_SOFT_GAME_MODE_OVERRIDE
      if (!Game->SoftGameModeOverride.IsNull()) {
        UMovieGraphGlobalGameOverridesNode *Overrides = NewNode<UMovieGraphGlobalGameOverridesNode>(*Graph);
        Overrides->bOverride_SoftGameModeOverride = true;
        Overrides->SoftGameModeOverride = Game->SoftGameModeOverride;
        GlobalNodes.Add(Overrides);
      }
#else
      if (Game->GameModeOverride)
        Unsupported.Add(TEXT("a game mode override"));
#endif
    } else {
      Unsupported.Add(Setting->GetClass()->GetName());
    }
  }
  if (const UMoviePipelineAntiAliasingSetting *AA = Config->FindSetting<UMoviePipelineAntiAliasingSetting>()) {
    if (Deferred && AA->IsEnabled()) {
      Deferred->bOverride_SpatialSampleCount = true;
      Deferred->SpatialSampleCount = AA->SpatialSampleCount;
      Deferred->bOverride_AntiAliasingMethod = AA->bOverrideAntiAliasing;
      Deferred->AntiAliasingMethod = AA->AntiAliasingMethod;
    }
  }
  if (!Deferred)
    Unsupported.Add(TEXT("a job with no deferred pass (the graph renders the deferred final image)"));
  if (Outputs.IsEmpty())
    Unsupported.Add(TEXT("a job with no frame output (png, jpg, bmp or exr)"));
  if (!Unsupported.IsEmpty()) {
    Graph->ClearFlags(RF_Public | RF_Standalone);
    Graph->MarkAsGarbage();
    OutMessage = FString::Printf(TEXT("The render graph has no node here for: %s. Render this job without renderGraph, or "
                                      "remove those settings."),
                                 *FString::Join(Unsupported, TEXT("; ")));
    OutCode = TEXT("MRQ_GRAPH_UNSUPPORTED_SETTING");
    return false;
  }
  TArray<UMovieGraphNode *> Branch = {Layer, Deferred};
  Branch.Append(Outputs);
  // A graph branch is one chain of setting nodes read from the output pin upstream: each frame output after the renderer.
  FString Refused;
  const bool bWired = Chain(*Graph, GlobalNodes, UMovieGraphNode::GlobalsPinName, Refused) &&
                      Chain(*Graph, Branch, FName(BranchName), Refused);
  if (!bWired) {
    OutMessage = FString::Printf(TEXT("The render graph refused the edge %s."), *Refused);
    OutCode = TEXT("MRQ_GRAPH_FAILED");
    return false;
  }
  McpSafeOperations::McpAnnounceIfNew(Graph);
  Graph->MarkPackageDirty();
  if (!McpSafeOperations::McpSafeAssetSave(Graph)) {
    OutMessage = FString::Printf(TEXT("The render graph %s could not be saved."), *Graph->GetPathName());
    OutCode = TEXT("MRQ_GRAPH_FAILED");
    return false;
  }
  Job->SetGraphPreset(Graph);
  if (!Job->IsUsingGraphConfiguration()) {
    OutMessage = TEXT("The job would not take its render graph.");
    OutCode = TEXT("MRQ_GRAPH_FAILED");
    return false;
  }
  return true;
}
#else
bool IsCompiledGraphJob(UMoviePipelineExecutorJob *) { return false; }
FString CompiledGraphPath(UMoviePipelineExecutorJob *) { return FString(); }
bool CompileRenderGraph(UMoviePipelineExecutorJob *, FString &OutMessage, FString &OutCode) {
  OutMessage = TEXT("This engine's Movie Render Graph lacks what renderGraph compiles to (custom playback range bounds "
                    "on the global output settings); render without renderGraph.");
  OutCode = TEXT("MRQ_GRAPH_UNAVAILABLE");
  return false;
}
#endif
} // namespace McpSequenceMovieRender

#endif
