#include "Foundation/BridgeHelpers/Blueprints/McpBPEveryRun.h"

#include "Foundation/BridgeHelpers/Blueprints/McpStandardMacros.h"

#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "K2Node_BaseAsyncTask.h"
#include "K2Node_CallFunction.h"
#include "K2Node_Event.h"
#include "K2Node_ExecutionSequence.h"
#include "K2Node_MacroInstance.h"
#include "K2Node_MultiGate.h"
#include "K2Node_Timeline.h"

namespace
{
// How a run leaves a node: by all of the exits listed, by one of them, or (for this run) by none.
enum class EMcpPassOn : uint8
{
  All,
  OneOf,
  None
};

bool McpIsExec(const UEdGraphPin* Pin) { return Pin && Pin->PinType.PinCategory == UEdGraphSchema_K2::PC_Exec; }

// The engine's loops, whose Completed exit runs once every loop ends; the body may run no time.
bool McpIsStandardLoop(const FString& Macro)
{
  static const TCHAR* const Loops[] = {TEXT("ForLoop"), TEXT("ForLoopWithBreak"), TEXT("ForEachLoop"),
                                       TEXT("ForEachLoopWithBreak"), TEXT("ReverseForEachLoop"), TEXT("WhileLoop")};
  for (const TCHAR* Loop : Loops)
  {
    if (Macro.Equals(Loop, ESearchCase::IgnoreCase)) return true;
  }
  return false;
}

EMcpPassOn McpHowItGoesOn(const UEdGraphNode* Node, TArray<const UEdGraphPin*>& Exits)
{
  for (const UEdGraphPin* Pin : Node->Pins)
  {
    if (McpIsExec(Pin) && Pin->Direction == EGPD_Output) Exits.Add(Pin);
  }
  const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
  if ((Call && Call->IsLatentFunction()) || Node->IsA<UK2Node_Timeline>() || Node->IsA<UK2Node_BaseAsyncTask>() ||
      Node->IsA<UK2Node_MultiGate>())
  {
    return EMcpPassOn::None;
  }
  if (Node->IsA<UK2Node_ExecutionSequence>()) return EMcpPassOn::All;
  if (const UK2Node_MacroInstance* Macro = Cast<UK2Node_MacroInstance>(Node))
  {
    const UEdGraph* Graph = Macro->GetMacroGraph();
    const FString Name = McpIsStandardMacro(Graph) ? Graph->GetName() : FString();
    if (McpIsStandardLoop(Name))
    {
      Exits.RemoveAll([](const UEdGraphPin* Exit) { return Exit->PinName != FName(TEXT("Completed")); });
      return EMcpPassOn::All;
    }
    // Is Valid and Flip Flop take one exit each run; Do Once, Do N, Gate and a project's macro may take none.
    const bool bOneOf = Name.Equals(TEXT("IsValid"), ESearchCase::IgnoreCase) || Name.Equals(TEXT("FlipFlop"), ESearchCase::IgnoreCase);
    return bOneOf ? EMcpPassOn::OneOf : EMcpPassOn::None;
  }
  // A Branch, a Switch, an impure cast, a call whose enum is its exits: one of them each run.
  return Exits.Num() > 1 ? EMcpPassOn::OneOf : EMcpPassOn::All;
}

// What runs every time a node runs, each node's answer kept. A node reached again while its own answer is being worked
// out (an exec loop) answers nothing: only what is sure without going round is kept.
struct FMcpEveryRun
{
  TMap<const UEdGraphNode*, TSet<const UEdGraphNode*>> Known;
  TSet<const UEdGraphNode*> Walking;

  TSet<const UEdGraphNode*> Of(const UEdGraphNode* Node)
  {
    if (const TSet<const UEdGraphNode*>* Done = Known.Find(Node)) return *Done;
    if (Walking.Contains(Node) || Walking.Num() >= 2048) return {};
    Walking.Add(Node);
    TArray<const UEdGraphPin*> Exits;
    const EMcpPassOn How = McpHowItGoesOn(Node, Exits);
    TSet<const UEdGraphNode*> Runs;
    bool bFirst = true;
    for (const UEdGraphPin* Exit : How == EMcpPassOn::None ? TArray<const UEdGraphPin*>() : Exits)
    {
      TSet<const UEdGraphNode*> Through;
      for (const UEdGraphPin* Link : Exit->LinkedTo)
      {
        if (const UEdGraphNode* Next = Link ? Link->GetOwningNode() : nullptr) Through.Append(Of(Next));
      }
      // All: each exit's runs add up. OneOf: only what every exit leads to (an unwired exit leads to nothing).
      Runs = How == EMcpPassOn::All ? Runs.Union(Through) : (bFirst ? Through : Runs.Intersect(Through));
      bFirst = false;
    }
    Runs.Add(Node);
    Walking.Remove(Node);
    Known.Add(Node, Runs);
    return Runs;
  }
};
} // namespace

bool McpIsEveryFrameEvent(const UEdGraphNode* Node)
{
  const UK2Node_Event* Event = Cast<UK2Node_Event>(Node);
  if (!Event || !Event->bOverrideFunction) return false; // a custom event is no override, whatever its name
  const FName Name = Event->EventReference.GetMemberName();
  return Name == FName(TEXT("ReceiveTick")) || Name == FName(TEXT("Tick")) || Name == FName(TEXT("BlueprintUpdateAnimation"));
}

TSet<const UEdGraphNode*> McpRunsEveryTime(const UEdGraphNode* Event)
{
  if (!Event) return {};
  FMcpEveryRun EveryRun;
  return EveryRun.Of(Event);
}

TSet<const UEdGraphNode*> McpRunsEveryTimeWithReads(const UEdGraphNode* Event)
{
  TSet<const UEdGraphNode*> Runs = McpRunsEveryTime(Event);
  TArray<const UEdGraphNode*> Open = Runs.Array();
  while (Open.Num() > 0)
  {
    for (const UEdGraphPin* Pin : Open.Pop()->Pins)
    {
      if (!Pin || McpIsExec(Pin) || Pin->Direction != EGPD_Input) continue;
      for (const UEdGraphPin* Link : Pin->LinkedTo)
      {
        const UEdGraphNode* Read = Link ? Link->GetOwningNode() : nullptr;
        // Only a pure node runs because it is read; an exec node's output holds what its own run left there.
        const bool bPure = Read && !Read->Pins.ContainsByPredicate([](const UEdGraphPin* Each) { return McpIsExec(Each); });
        if (bPure && !Runs.Contains(Read))
        {
          Runs.Add(Read);
          Open.Add(Read);
        }
      }
    }
  }
  return Runs;
}
