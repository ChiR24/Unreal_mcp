// Copyright (c) 2025 EngineWire Contributors
// The squad's engine assets beside the soldier: its Blackboard (the cover it claimed, the threat, its order), its
// Behavior Tree (a branch for each order: Cover, once the leader has put the squad's assignment in the cover key, moves
// there and holds; Advance waits a moment, asks its query into the cover key, moves there and holds; Suppress turns to
// the threat and holds; else hold) with the editor graph made from it, the cover and
// advance queries, and the two EQS context Blueprints. Loaded when they exist, made when not; anything of another kind already
// at a name is refused.
#include "Domains/AI/McpAIContext.h"
#include "Domains/AI/Tactics/McpTacticsPlanGraphs.h"
#include "Domains/AI/Tactics/McpTacticsProps.h"
#include "Domains/BehaviorTree/McpBTPrivate.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Int.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/Composites/BTComposite_Selector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Decorators/BTDecorator_Blackboard.h"
#include "BehaviorTree/Services/BTService_DefaultFocus.h"
#include "BehaviorTree/Tasks/BTTask_MoveTo.h"
#include "BehaviorTree/Tasks/BTTask_RotateToFaceBBEntry.h"
#include "BehaviorTree/Tasks/BTTask_RunEQSQuery.h"
#include "BehaviorTree/Tasks/BTTask_Wait.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EnvironmentQuery/Contexts/EnvQueryContext_BlueprintBase.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpTactics {
namespace {

// The asset at ObjectPath when it is a Class, null otherwise; bOther when something else sits there.
template <typename T> T *Find(const FString &ObjectPath, bool &bOther) {
  using namespace Props;
  UObject *Any = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  bOther = Any && !Any->IsA<T>();
  return Cast<T>(Any);
}

template <typename T> T *Make(const FString &ObjectPath, bool bCreate, TArray<FString> &Created, FString &Why, FString &Code) {
  using namespace Props;
  bool bOther = false;
  if (T *Found = Find<T>(ObjectPath, bOther)) {
    return Found;
  }
  if (bOther || !bCreate) {
    Why = bOther ? FString::Printf(TEXT("%s is not a %s; move it or compile another soldier"), *ObjectPath, *T::StaticClass()->GetName())
                 : FString::Printf(TEXT("%s is missing: compile_squad_tactics writes it"), *ObjectPath);
    Code = bOther ? TEXT("ASSET_ALREADY_EXISTS") : TEXT("NOT_COMPILED");
    return nullptr;
  }
  const FString Package = FPackageName::ObjectPathToPackageName(ObjectPath);
  T *Made = McpAIHandlers::CreateAIAssetInPackage<T>(FPackageName::GetLongPackagePath(Package), FPackageName::GetShortName(Package),
                                                      *T::StaticClass()->GetName(), Why, Code);
  if (Made) {
    Created.Add(ObjectPath);
  }
  return Made;
}

UBlueprint *Context(const FString &ObjectPath, bool bCreate, TArray<FString> &Created, FString &Why, FString &Code) {
  using namespace Props;
  bool bOther = false;
  UBlueprint *Found = Find<UBlueprint>(ObjectPath, bOther);
  if (Found && Found->ParentClass && Found->ParentClass->IsChildOf(UEnvQueryContext_BlueprintBase::StaticClass())) {
    return Found;
  }
  if (Found || bOther || !bCreate) {
    Why = Found || bOther ? FString::Printf(TEXT("%s is not an EQS context Blueprint; move it or compile another soldier"), *ObjectPath)
                          : FString::Printf(TEXT("%s is missing: compile_squad_tactics writes it"), *ObjectPath);
    Code = Found || bOther ? TEXT("ASSET_ALREADY_EXISTS") : TEXT("NOT_COMPILED");
    return nullptr;
  }
  const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
  UPackage *Package = McpCreatePackageForNewAsset(PackageName, Why, Code);
  UBlueprint *Made = Package ? FKismetEditorUtilities::CreateBlueprint(UEnvQueryContext_BlueprintBase::StaticClass(), Package,
                                                                        FName(*FPackageName::GetShortName(PackageName)), BPTYPE_Normal,
                                                                        UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass())
                             : nullptr;
  if (Made) {
    FAssetRegistryModule::AssetCreated(Made);
    Created.Add(ObjectPath);
  } else if (Package) {
    Why = FString::Printf(TEXT("Could not create %s"), *ObjectPath);
    Code = TEXT("CREATION_FAILED");
  }
  return Made;
}

// A key by name: the node resolves it against the tree's Blackboard when the tree loads.
FString KeyText(const TCHAR *Key = CoverKey) { return FString::Printf(TEXT("(SelectedKeyName=\"%s\")"), Key); }

// The orders the tree's branches run, in its selector's order.
const EOrder Branches[] = {EOrder::Cover, EOrder::Advance, EOrder::Suppress};
} // namespace

bool Assets(const UBlueprint &Soldier, bool bCreate, FAssets &Out, FString &OutWhy, FString &OutCode) {
  using namespace Props;
  const FNames N = NamesFor(Soldier);
  Out.Blackboard = Make<UBlackboardData>(N.Blackboard, bCreate, Out.Created, OutWhy, OutCode);
  Out.Query = Out.Blackboard ? Make<UEnvQuery>(N.Query, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Advance = Out.Query ? Make<UEnvQuery>(N.Advance, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Tree = Out.Advance ? Make<UBehaviorTree>(N.Tree, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Threat = Out.Tree ? Context(N.Threat, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Claims = Out.Threat ? Context(N.Claims, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  return Out.Claims != nullptr;
}

void WriteBlackboard(UBlackboardData &Blackboard) {
  using namespace Props;
  Blackboard.Modify();
  const auto Key = [&](const TCHAR *Name, UClass *Type) {
    FBlackboardEntry *Entry = Blackboard.Keys.FindByPredicate([&](const FBlackboardEntry &E) { return E.EntryName == FName(Name); });
    if (!Entry) {
      Entry = &Blackboard.Keys.AddDefaulted_GetRef();
      Entry->EntryName = Name;
    }
    if (!Entry->KeyType || Entry->KeyType->GetClass() != Type) {
      Entry->KeyType = NewObject<UBlackboardKeyType>(&Blackboard, Type);
    }
    return Entry->KeyType;
  };
  Key(CoverKey, UBlackboardKeyType_Vector::StaticClass());
  Cast<UBlackboardKeyType_Object>(Key(ThreatKey, UBlackboardKeyType_Object::StaticClass()))->BaseClass = AActor::StaticClass();
  Key(OrderKey, UBlackboardKeyType_Int::StaticClass());
  Blackboard.MarkPackageDirty();
}

void WriteTree(UBehaviorTree &Tree, UBlackboardData &Blackboard, UEnvQuery &Advance, const FSpec &Spec) {
  using namespace Props;
  Tree.Modify();
#if WITH_EDITORONLY_DATA
  // The editor graph is made again from the tree below: a graph left from an earlier compile would rebuild that tree.
  if (Tree.BTGraph) {
    Tree.BTGraph->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
    Tree.BTGraph = nullptr;
  }
#endif
  Tree.RootDecorators.Reset();
  Tree.RootDecoratorOps.Reset();
  UBTComposite_Selector *Root = NewObject<UBTComposite_Selector>(&Tree);
  const auto Wait = [&](double Seconds) {
    UBTTaskNode *Task = NewObject<UBTTask_Wait>(&Tree);
    PutNumber(*Task, TEXT("WaitTime"), Seconds);
    PutNumber(*Task, TEXT("RandomDeviation"), Spec.HoldJitter);
    return Task;
  };
  for (const EOrder Order : Branches) {
    UBTComposite_Sequence *Branch = NewObject<UBTComposite_Sequence>(&Tree);
    const auto Add = [&](UBTTaskNode *Task) {
      Branch->Children.AddDefaulted_GetRef().ChildTask = Task;
      return Task;
    };
    if (Order == EOrder::Suppress) {
      // The controller's focus stays on the threat while the branch runs: its aim (the control rotation) tracks it.
      UBTService_DefaultFocus *Aim = NewObject<UBTService_DefaultFocus>(&Tree);
      Put(*Aim, TEXT("BlackboardKey"), KeyText(ThreatKey));
      Branch->Services.Add(Aim);
      Put(*Add(NewObject<UBTTask_RotateToFaceBBEntry>(&Tree)), TEXT("BlackboardKey"), KeyText(ThreatKey));
    } else {
      if (Order == EOrder::Advance) {
        Add(Wait(Spec.HoldJitter)); // the squad does not all choose in the same frame
        UBTTaskNode *Ask = Add(NewObject<UBTTask_RunEQSQuery>(&Tree));
        Put(*Ask, TEXT("EQSRequest"), FString::Printf(TEXT("(QueryTemplate=\"%s\",RunMode=SingleResult)"), *Advance.GetPathName()));
        Put(*Ask, TEXT("BlackboardKey"), KeyText());
      }
      UBTTaskNode *Move = Add(NewObject<UBTTask_MoveTo>(&Tree));
      Put(*Move, TEXT("BlackboardKey"), KeyText());
      PutNumber(*Move, TEXT("AcceptableRadius"), Spec.Accept);
    }
    Add(Wait(Spec.Hold));
    // Runs while the soldier's order is this one: a new order aborts it, and a lower branch, at once.
    UBTDecorator_Blackboard *When = NewObject<UBTDecorator_Blackboard>(&Tree);
    Put(*When, TEXT("BlackboardKey"), KeyText(OrderKey));
    Put(*When, TEXT("ArithmeticOperation"), TEXT("Equal"));
    Put(*When, TEXT("OperationType"), FString::FromInt(EArithmeticKeyOperation::Equal));
    Put(*When, TEXT("IntValue"), FString::FromInt(int32(Order)));
    Put(*When, TEXT("FlowAbortMode"), TEXT("Both"));
    FBTCompositeChild &Child = Root->Children.AddDefaulted_GetRef();
    Child.ChildComposite = Branch;
    Child.Decorators.Add(When);
    if (Order == EOrder::Cover) {
      // and its cover is assigned: the leader's assignment starts it, a dropped claim stops it.
      UBTDecorator_Blackboard *Assigned = NewObject<UBTDecorator_Blackboard>(&Tree);
      Put(*Assigned, TEXT("BlackboardKey"), KeyText());
      Put(*Assigned, TEXT("BasicOperation"), TEXT("Set"));
      Put(*Assigned, TEXT("OperationType"), FString::FromInt(EBasicKeyOperation::Set));
      Put(*Assigned, TEXT("FlowAbortMode"), TEXT("Both"));
      Child.Decorators.Add(Assigned);
    }
  }
  Root->Children.AddDefaulted_GetRef().ChildTask = Wait(Spec.Hold); // Hold
  Tree.RootNode = Root;
  UBehaviorTree *Ptr = &Tree;
  UEdGraph *Graph = nullptr;
  McpBehaviorTreeHandlers::EnsureBehaviorTreeGraph(Ptr, Graph);
#if MCP_HAS_BEHAVIOR_TREE_GRAPH
  if (UEdGraphNode *GraphRoot = McpBehaviorTreeHandlers::FindBehaviorTreeGraphRoot(Graph)) {
    Put(*GraphRoot, TEXT("BlackboardAsset"), Blackboard.GetPathName());
  }
#endif
  // After the graph: a new graph's root node takes the configured default Blackboard, else any one loaded, onto the tree.
  Tree.BlackboardAsset = &Blackboard;
  Tree.MarkPackageDirty();
}

bool ReadTree(const UBehaviorTree &Tree, const UEnvQuery &Advance, FSpec &Out, FString &OutWhy) {
  using namespace Props;
  FString Wrong;
  const auto Check = [&Wrong](bool bHolds, const FString &What) {
    if (!bHolds && Wrong.IsEmpty()) {
      Wrong = What;
    }
    return bHolds && Wrong.IsEmpty();
  };
  const UBTCompositeNode *Root = Tree.RootNode;
  if (Check(Root && Root->IsA<UBTComposite_Selector>() && Root->Children.Num() == 4, TEXT("its root is not a selector of four")) &&
      Check(Root->Children[3].ChildTask && Root->Children[3].ChildTask->GetClass() == UBTTask_Wait::StaticClass(), TEXT("its last branch is not a hold"))) {
    for (int32 B = 0; B < UE_ARRAY_COUNT(Branches); ++B) {
      const FBTCompositeChild &Child = Root->Children[B];
      const UBTCompositeNode *Branch = Child.ChildComposite;
      const bool bCover = Branches[B] == EOrder::Cover, bSuppress = Branches[B] == EOrder::Suppress;
      const UBTDecorator *When = Child.Decorators.Num() == (bCover ? 2 : 1) ? Child.Decorators[0] : nullptr;
      const UBTDecorator *Assigned = bCover && When ? Child.Decorators[1] : nullptr;
      const FString Name = OrderName(int32(Branches[B]));
      if (!Check(Branch && Branch->IsA<UBTComposite_Sequence>(), Name + TEXT(" is not a sequence")) ||
          !Check(When && When->IsA<UBTDecorator_Blackboard>(), Name + TEXT(" has no Blackboard condition")) ||
          !Check(NameIn(*When, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == OrderKey, Name + TEXT("'s condition reads another key")) ||
          !Check(Number(*When, TEXT("IntValue")) == double(Branches[B]) && Number(*When, TEXT("OperationType")) == double(EArithmeticKeyOperation::Equal),
                 FString::Printf(TEXT("%s's condition is not %s == %d (it tests %g by operation %g)"), *Name, OrderKey, int32(Branches[B]), Number(*When, TEXT("IntValue")),
                                 Number(*When, TEXT("OperationType")))) ||
          !Check(!bCover || (Assigned && Assigned->IsA<UBTDecorator_Blackboard>() && NameIn(*Assigned, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == CoverKey &&
                             Number(*Assigned, TEXT("OperationType")) == double(EBasicKeyOperation::Set)),
                 FString::Printf(TEXT("%s does not wait for %s to be set"), *Name, CoverKey))) {
        break;
      }
      const UClass *Advances[] = {UBTTask_Wait::StaticClass(), UBTTask_RunEQSQuery::StaticClass(), UBTTask_MoveTo::StaticClass(), UBTTask_Wait::StaticClass()};
      const UClass *Covers[] = {UBTTask_MoveTo::StaticClass(), UBTTask_Wait::StaticClass()};
      const UClass *Turns[] = {UBTTask_RotateToFaceBBEntry::StaticClass(), UBTTask_Wait::StaticClass()};
      const UClass *const *Want = bSuppress ? Turns : bCover ? Covers : Advances;
      const int32 Steps = bSuppress || bCover ? 2 : 4;
      bool bSteps = Branch->Children.Num() == Steps;
      for (int32 I = 0; bSteps && I < Steps; ++I) {
        bSteps = Branch->Children[I].ChildTask && Branch->Children[I].ChildTask->GetClass() == Want[I] && !Branch->Children[I].ChildComposite;
      }
      if (!Check(bSteps, Name + (bSuppress ? TEXT(" does not turn to the threat and hold") : bCover ? TEXT(" does not move and hold") : TEXT(" does not wait, ask, move and hold")))) {
        break;
      }
      if (bSuppress) {
        Check(NameIn(*Branch->Children[0].ChildTask, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == ThreatKey, Name + TEXT(" does not face the threat"));
        const UBTService *Aim = Branch->Services.Num() == 1 ? Branch->Services[0].Get() : nullptr;
        Check(Aim && Aim->GetClass() == UBTService_DefaultFocus::StaticClass() && NameIn(*Aim, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == ThreatKey,
              Name + TEXT(" does not keep its focus on the threat"));
        continue;
      }
      const UBTTaskNode *Move = Branch->Children[Steps - 2].ChildTask;
      Check(NameIn(*Move, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == CoverKey, FString::Printf(TEXT("%s does not move to %s"), *Name, CoverKey));
      Out.Accept = Number(*Move, TEXT("AcceptableRadius"));
      if (!bCover) {
        const UBTTaskNode *Ask = Branch->Children[1].ChildTask;
        Check(ObjectOf(*Ask, TEXT("QueryTemplate"), TEXT("EQSRequest")) == &Advance, FString::Printf(TEXT("%s does not ask %s"), *Name, *Advance.GetName()));
        Check(NameIn(*Ask, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) == CoverKey, FString::Printf(TEXT("%s does not ask into %s"), *Name, CoverKey));
        Out.HoldJitter = Number(*Branch->Children[0].ChildTask, TEXT("WaitTime"));
      }
    }
  }
  if (!Wrong.IsEmpty()) {
    OutWhy = FString::Printf(TEXT("%s is not the tree this compile writes (a selector on %s: cover, advance and suppress branches, else hold): %s"), *Tree.GetName(), OrderKey, *Wrong);
    return false;
  }
  Out.Hold = Number(*Root->Children[3].ChildTask, TEXT("WaitTime"));
  return true;
}
} // namespace McpTactics
