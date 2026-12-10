#include "Foundation/BridgeHelpers/Blueprints/McpBPGraphChecks.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPEveryRun.h"

#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "K2Node_CallFunction.h"
#include "Kismet/KismetSystemLibrary.h"

namespace
{
// A call that starts its wait over each time it runs: a timer set again, or a Retriggerable Delay.
bool McpRestartsWait(const UK2Node_CallFunction* Call)
{
  const UFunction* Function = Call ? Call->GetTargetFunction() : nullptr;
  if (!Function || Function->GetOwnerClass() != UKismetSystemLibrary::StaticClass()) return false;
  const FName Name = Function->GetFName();
  return Name == GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, K2_SetTimer) ||
         Name == GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, K2_SetTimerDelegate) ||
         Name == GET_FUNCTION_NAME_CHECKED(UKismetSystemLibrary, RetriggerableDelay);
}

// The first call, in the graph's order, that an every-frame event runs each time it runs and that starts its wait over.
const UK2Node_CallFunction* McpFindEveryFrameRestart(const UEdGraph* Graph, const UEdGraphNode* Event)
{
  const TSet<const UEdGraphNode*> Runs = McpRunsEveryTime(Event);
  for (const UEdGraphNode* Node : Graph->Nodes)
  {
    const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
    if (Runs.Contains(Node) && McpRestartsWait(Call)) return Call;
  }
  return nullptr;
}
}

void McpAddTickRestartWarnings(const UBlueprint* Blueprint, TArray<TSharedPtr<FJsonValue>>& Diagnostics, int32 MaxDiagnostics)
{
  if (!Blueprint) return;
  TArray<UEdGraph*> Graphs;
  Blueprint->GetAllGraphs(Graphs);
  for (const UEdGraph* Graph : Graphs)
  {
    if (!Graph) continue;
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
      if (!McpIsEveryFrameEvent(Node)) continue;
      const UK2Node_CallFunction* Restart = McpFindEveryFrameRestart(Graph, Node);
      if (!Restart || Diagnostics.Num() >= MaxDiagnostics) continue;
      McpAddCheckWarning(Diagnostics, FString::Printf(
          TEXT("%s in %s runs on every frame from %s, and each call starts its wait over, so a wait longer than a frame "
               "never ends: the timer never fires, or nothing after the delay runs. Start it once, from BeginPlay or "
               "behind a Do Once or a Branch on a flag."),
          *McpNodeLabel(Restart), *Graph->GetName(), *McpNodeLabel(Node)));
    }
  }
}
