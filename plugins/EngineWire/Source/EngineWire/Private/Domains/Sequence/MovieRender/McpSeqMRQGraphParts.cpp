// Copyright (c) 2025 EngineWire Contributors
//
// The Movie Render Graph compile's parts (McpSeqMRQInternal.h, GraphParts): the job's graph package, the graph output
// node for a job output, the graph's file name tokens, nodes chained into an output pin and checked by their pins,
// unused node defaults cleared, the graph built apart, and put in its package once it saves.
#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE && MCP_HAS_MOVIE_RENDER_GRAPH

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphPin.h"
#include "MoviePipelineImageSequenceOutput.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UnrealType.h"

namespace McpSequenceMovieRender::GraphParts {
const TCHAR *const GraphFolder = TEXT("/Game/EngineWire/RenderGraphs");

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

// A graph for PackagePath built in the transient package, with its Beauty branch: the earlier compile's graph stays in
// its package, and the job on it, until InstallGraph has saved this one there.
UMovieGraphConfig *NewGraph(const FString &PackagePath, const TCHAR *GraphBranch) {
  const FName Name = MakeUniqueObjectName(GetTransientPackage(), UMovieGraphConfig::StaticClass(),
                                          FName(*FPackageName::GetLongPackageAssetName(PackagePath)));
  UMovieGraphConfig *Graph = NewObject<UMovieGraphConfig>(GetTransientPackage(), Name, RF_Transactional);
  if (!Graph)
    return nullptr;
  UMovieGraphInput *Input = Graph->AddInput();
  UMovieGraphOutput *Output = Graph->AddOutput();
  if (!Input || !Output || !Input->SetMemberName(GraphBranch) || !Output->SetMemberName(GraphBranch))
    return nullptr;
  // A rename does not reach the input and output nodes' pins on its own; without this their pins keep the first name.
  Graph->GetInputNode()->UpdatePins();
  Graph->GetOutputNode()->UpdatePins();
  return Graph;
}

bool InstallGraph(UMovieGraphConfig &Graph, const FString &PackagePath) {
  const FString Name = FPackageName::GetLongPackageAssetName(PackagePath);
  UPackage *Loaded = FindPackage(nullptr, *PackagePath);
  UObject *Old = Loaded ? StaticFindObjectFast(UObject::StaticClass(), Loaded, *Name) : nullptr;
  const ERenameFlags Flags = REN_DontCreateRedirectors | REN_NonTransactional;
  if (Old)
    Old->Rename(*MakeUniqueObjectName(GetTransientPackage(), Old->GetClass(), *Name).ToString(), GetTransientPackage(), Flags);
  // Made through the shared helper: a name the engine stops on, or a path outside the caller's, is refused.
  UPackage *Package = McpCreatePackageOrNull(PackagePath);
  const bool bPlaced = Package && Graph.Rename(*Name, Package, Flags);
  if (bPlaced)
    Graph.SetFlags(RF_Public | RF_Standalone | RF_Transactional);
  if (bPlaced && McpSafeOperations::McpSafeAssetSave(&Graph)) {
    if (Old) {
      Old->ClearFlags(RF_Public | RF_Standalone);
      Old->MarkAsGarbage();
    }
    return true;
  }
  if (bPlaced) {
    Graph.ClearFlags(RF_Public | RF_Standalone);
    Graph.Rename(nullptr, GetTransientPackage(), Flags);
  }
  Graph.MarkAsGarbage();
  if (Old)
    Old->Rename(*Name, Loaded, Flags);
  return false;
}
} // namespace McpSequenceMovieRender::GraphParts

#endif
