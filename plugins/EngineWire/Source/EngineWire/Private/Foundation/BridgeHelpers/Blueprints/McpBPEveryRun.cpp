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
#include "K2Node_Switch.h"
#include "K2Node_SwitchEnum.h"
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

// The exits a run leaves Node by in this frame: every exec output but those that wait (McpWaitsThrough).
void McpExecExits(const UEdGraphNode* Node, TArray<const UEdGraphPin*>& Exits)
{
  for (const UEdGraphPin* Pin : Node->Pins)
  {
    if (McpIsExec(Pin) && Pin->Direction == EGPD_Output && !McpWaitsThrough(Node, Pin)) Exits.Add(Pin);
  }
}

EMcpPassOn McpHowItGoesOn(const UEdGraphNode* Node, TArray<const UEdGraphPin*>& Exits)
{
  McpExecExits(Node, Exits);
  if (Node->IsA<UK2Node_MultiGate>()) return EMcpPassOn::None;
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
  // A Switch without a Default exit runs no case when the value matches none; one on an enum has a case per value.
  const UK2Node_Switch* Switch = Cast<UK2Node_Switch>(Node);
  if (Switch && !Switch->bHasDefaultPin && !Switch->IsA<UK2Node_SwitchEnum>()) return EMcpPassOn::None;
  // A Branch, a Switch, an impure cast, a call whose enum is its exits: one of them each run. A latent call or a
  // timeline is left with no exit for this run, an async task with its then.
  return Exits.Num() > 1 ? EMcpPassOn::OneOf : EMcpPassOn::All;
}

bool McpIsPure(const UEdGraphNode* Node)
{
  return Node && !Node->Pins.ContainsByPredicate([](const UEdGraphPin* Each) { return McpIsExec(Each); });
}

// The pure nodes Node reads, and those they read: each runs again for every node that reads it. An exec node's output
// holds what its own run left there, so it is not followed.
void McpAddReads(const UEdGraphNode* Node, TSet<const UEdGraphNode*>& Into)
{
  TArray<const UEdGraphNode*> Open = {Node};
  while (Open.Num() > 0)
  {
    for (const UEdGraphPin* Pin : Open.Pop()->Pins)
    {
      if (!Pin || McpIsExec(Pin) || Pin->Direction != EGPD_Input) continue;
      for (const UEdGraphPin* Link : Pin->LinkedTo)
      {
        const UEdGraphNode* Read = Link ? Link->GetOwningNode() : nullptr;
        if (McpIsPure(Read) && !Into.Contains(Read))
        {
          Into.Add(Read);
          Open.Add(Read);
        }
      }
    }
  }
}

// What runs every time a node runs. A node reached again while its own answer is being worked out (an exec loop)
// answers nothing: only what is sure without going round is kept. An answer cut short by a loop back to a node further
// up the walk holds only inside that walk, so it is kept for reuse only once the walk is back at that node; the same
// graph then gives the same answer whichever way of a Branch is walked first. With reads, each node's answer holds the
// pure nodes it reads, so a read on every way of a Branch is kept where the ways meet.
struct FMcpEveryRun
{
  bool bWithReads = false;
  TMap<const UEdGraphNode*, TSet<const UEdGraphNode*>> Known;
  TMap<const UEdGraphNode*, int32> Walking; // each node being worked out, with its depth in the walk
  int32 Budget = 1000000;                   // walks past it answer nothing: fewer nodes named, never more

  // OutCut: the shallowest depth of a node being worked out that this answer stopped at, MAX_int32 when none.
  TSet<const UEdGraphNode*> Of(const UEdGraphNode* Node, int32& OutCut)
  {
    OutCut = MAX_int32;
    if (const TSet<const UEdGraphNode*>* Done = Known.Find(Node)) return *Done;
    if (const int32* Depth = Walking.Find(Node))
    {
      OutCut = *Depth;
      return {};
    }
    if (Walking.Num() >= 2048 || --Budget < 0)
    {
      OutCut = 0;
      return {};
    }
    const int32 Mine = Walking.Num();
    Walking.Add(Node, Mine);
    TArray<const UEdGraphPin*> Exits;
    const EMcpPassOn How = McpHowItGoesOn(Node, Exits);
    TSet<const UEdGraphNode*> Runs;
    bool bFirst = true;
    for (const UEdGraphPin* Exit : How == EMcpPassOn::None ? TArray<const UEdGraphPin*>() : Exits)
    {
      TSet<const UEdGraphNode*> Through;
      for (const UEdGraphPin* Link : Exit->LinkedTo)
      {
        int32 Cut = MAX_int32;
        if (const UEdGraphNode* Next = Link ? Link->GetOwningNode() : nullptr) Through.Append(Of(Next, Cut));
        OutCut = FMath::Min(OutCut, Cut);
      }
      // All: each exit's runs add up. OneOf: only what every exit leads to (an unwired exit leads to nothing).
      Runs = How == EMcpPassOn::All ? Runs.Union(Through) : (bFirst ? Through : Runs.Intersect(Through));
      bFirst = false;
    }
    Runs.Add(Node);
    if (bWithReads) McpAddReads(Node, Runs);
    Walking.Remove(Node);
    if (OutCut >= Mine)
    {
      Known.Add(Node, Runs);
      OutCut = MAX_int32;
    }
    return Runs;
  }
};
} // namespace

bool McpWaitsThrough(const UEdGraphNode* Node, const UEdGraphPin* Out)
{
  const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
  if ((Call && Call->IsLatentFunction()) || (Node && Node->IsA<UK2Node_Timeline>())) return true;
  // The engine runs an async task's then right after starting it, and when it could not start: only the others wait.
  return Node && Node->IsA<UK2Node_BaseAsyncTask>() && Out && Out->PinName != UEdGraphSchema_K2::PN_Then;
}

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
  int32 Cut = MAX_int32;
  return EveryRun.Of(Event, Cut);
}

TSet<const UEdGraphNode*> McpRunsEveryTimeWithReads(const UEdGraphNode* Event)
{
  if (!Event) return {};
  FMcpEveryRun EveryRun;
  EveryRun.bWithReads = true;
  int32 Cut = MAX_int32;
  return EveryRun.Of(Event, Cut);
}

TSet<const UEdGraphNode*> McpMayRunWithReads(const UEdGraphNode* Event)
{
  TSet<const UEdGraphNode*> Runs;
  TArray<const UEdGraphNode*> Open;
  if (Event) Open.Add(Event);
  while (Open.Num() > 0)
  {
    const UEdGraphNode* Node = Open.Pop();
    if (!Node || Runs.Contains(Node)) continue;
    Runs.Add(Node);
    McpAddReads(Node, Runs);
    TArray<const UEdGraphPin*> Exits;
    McpExecExits(Node, Exits);
    for (const UEdGraphPin* Exit : Exits)
    {
      for (const UEdGraphPin* Link : Exit->LinkedTo)
      {
        if (Link) Open.Add(Link->GetOwningNode());
      }
    }
  }
  return Runs;
}
