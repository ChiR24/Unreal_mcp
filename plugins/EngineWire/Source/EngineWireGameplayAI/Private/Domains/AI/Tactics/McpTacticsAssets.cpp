// Copyright (c) 2025 EngineWire Contributors
// The squad's engine assets beside the soldier: its Blackboard (the cover it claimed, the threat), its Behavior Tree
// (wait a moment, ask the cover query into the cover key, move there, hold) with the editor graph made from it, the
// query, and the two EQS context Blueprints. Loaded when they exist, made when not; anything of another kind already
// at a name is refused.
#include "Domains/AI/McpAIContext.h"
#include "Domains/AI/Tactics/McpTactics.h"
#include "Domains/AI/Tactics/McpTacticsProps.h"
#include "Domains/BehaviorTree/McpBTPrivate.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"

#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Object.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Vector.h"
#include "BehaviorTree/Composites/BTComposite_Sequence.h"
#include "BehaviorTree/Tasks/BTTask_MoveTo.h"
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
  UObject *Any = StaticLoadObject(UObject::StaticClass(), nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
  bOther = Any && !Any->IsA<T>();
  return Cast<T>(Any);
}

template <typename T> T *Make(const FString &ObjectPath, bool bCreate, TArray<FString> &Created, FString &Why, FString &Code) {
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

// The key by name: the task resolves it against the tree's Blackboard when the tree loads.
FString KeyText() { return FString::Printf(TEXT("(SelectedKeyName=\"%s\")"), CoverKey); }
} // namespace

bool Assets(const UBlueprint &Soldier, bool bCreate, FAssets &Out, FString &OutWhy, FString &OutCode) {
  const FNames N = NamesFor(Soldier);
  Out.Blackboard = Make<UBlackboardData>(N.Blackboard, bCreate, Out.Created, OutWhy, OutCode);
  Out.Query = Out.Blackboard ? Make<UEnvQuery>(N.Query, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Tree = Out.Query ? Make<UBehaviorTree>(N.Tree, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Threat = Out.Tree ? Context(N.Threat, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  Out.Claims = Out.Threat ? Context(N.Claims, bCreate, Out.Created, OutWhy, OutCode) : nullptr;
  return Out.Claims != nullptr;
}

void WriteBlackboard(UBlackboardData &Blackboard) {
  Blackboard.Modify();
  for (const bool bCover : {true, false}) {
    const FName Name(bCover ? CoverKey : ThreatKey);
    FBlackboardEntry *Entry = Blackboard.Keys.FindByPredicate([&](const FBlackboardEntry &E) { return E.EntryName == Name; });
    if (!Entry) {
      Entry = &Blackboard.Keys.AddDefaulted_GetRef();
      Entry->EntryName = Name;
    }
    if (bCover && !Cast<UBlackboardKeyType_Vector>(Entry->KeyType)) {
      Entry->KeyType = NewObject<UBlackboardKeyType_Vector>(&Blackboard);
    } else if (!bCover && !Cast<UBlackboardKeyType_Object>(Entry->KeyType)) {
      UBlackboardKeyType_Object *Object = NewObject<UBlackboardKeyType_Object>(&Blackboard);
      Object->BaseClass = AActor::StaticClass();
      Entry->KeyType = Object;
    }
  }
  Blackboard.MarkPackageDirty();
}

void WriteTree(UBehaviorTree &Tree, UBlackboardData &Blackboard, UEnvQuery &Query, const FSpec &Spec) {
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
  UBTComposite_Sequence *Root = NewObject<UBTComposite_Sequence>(&Tree);
  const auto Add = [&](UBTTaskNode *Task) {
    FBTCompositeChild Child;
    Child.ChildTask = Task;
    Root->Children.Add(Child);
    return Task;
  };
  const auto Wait = [&](double Seconds) {
    UBTTaskNode *Task = NewObject<UBTTask_Wait>(&Tree);
    PutNumber(*Task, TEXT("WaitTime"), Seconds);
    PutNumber(*Task, TEXT("RandomDeviation"), Spec.HoldJitter);
    Add(Task);
  };
  Wait(Spec.HoldJitter); // the squad does not all choose in the same frame
  UBTTaskNode *Ask = Add(NewObject<UBTTask_RunEQSQuery>(&Tree));
  Put(*Ask, TEXT("EQSRequest"), FString::Printf(TEXT("(QueryTemplate=\"%s\",RunMode=SingleResult)"), *Query.GetPathName()));
  Put(*Ask, TEXT("BlackboardKey"), KeyText());
  UBTTaskNode *Move = Add(NewObject<UBTTask_MoveTo>(&Tree));
  Put(*Move, TEXT("BlackboardKey"), KeyText());
  PutNumber(*Move, TEXT("AcceptableRadius"), Spec.Accept);
  Wait(Spec.Hold);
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

bool ReadTree(const UBehaviorTree &Tree, const UEnvQuery &Query, FSpec &Out, FString &OutWhy) {
  using namespace Props;
  const UBTCompositeNode *Root = Tree.RootNode;
  const UClass *Want[] = {UBTTask_Wait::StaticClass(), UBTTask_RunEQSQuery::StaticClass(), UBTTask_MoveTo::StaticClass(), UBTTask_Wait::StaticClass()};
  bool bShape = Root && Root->IsA<UBTComposite_Sequence>() && Root->Children.Num() == 4;
  for (int32 I = 0; bShape && I < 4; ++I) {
    bShape = Root->Children[I].ChildTask && Root->Children[I].ChildTask->GetClass() == Want[I] && Root->Children[I].ChildComposite == nullptr;
  }
  const UBTTaskNode *Ask = bShape ? Root->Children[1].ChildTask : nullptr;
  const UBTTaskNode *Move = bShape ? Root->Children[2].ChildTask : nullptr;
  if (!bShape || ObjectOf(*Ask, TEXT("QueryTemplate"), TEXT("EQSRequest")) != &Query || NameIn(*Ask, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) != CoverKey ||
      NameIn(*Move, TEXT("BlackboardKey"), TEXT("SelectedKeyName")) != CoverKey) {
    OutWhy = FString::Printf(TEXT("%s is not the tree this compile writes: a sequence that waits, asks %s into %s, moves there and holds"),
                             *Tree.GetName(), *Query.GetName(), CoverKey);
    return false;
  }
  Out.HoldJitter = Number(*Root->Children[0].ChildTask, TEXT("WaitTime"));
  Out.Accept = Number(*Move, TEXT("AcceptableRadius"));
  Out.Hold = Number(*Root->Children[3].ChildTask, TEXT("WaitTime"));
  return true;
}
} // namespace McpTactics
