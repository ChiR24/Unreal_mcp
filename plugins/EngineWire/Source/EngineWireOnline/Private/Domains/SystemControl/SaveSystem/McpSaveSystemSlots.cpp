// Copyright (c) 2025 EngineWire Contributors
// Who else saves through a slot. Two save systems on one slot and user index write over each other's saves, and with
// different SaveGame classes each one's load of the other's save fails its cast, so the player's progress is lost.
// The Blueprints that can use a slot are the ones that reference a SaveGame Blueprint (a Blueprint that saves or loads
// one names its class), found from the asset registry without loading anything else; each is read for its
// SaveGameToSlot and LoadGameFromSlot calls: the slot and user index on the pins (a literal, or the Blueprint's own
// variable read straight into the pin, as compile_save_system's SaveSlotName is), and the SaveGame class written, or
// the one a load is cast to.
#include "Domains/SystemControl/SaveSystem/McpSaveSystem.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "EdGraph/EdGraph.h"
#include "Engine/Blueprint.h"
#include "GameFramework/SaveGame.h"
#include "K2Node_CallFunction.h"
#include "K2Node_DynamicCast.h"
#include "K2Node_VariableGet.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

namespace McpSaveSystem {
namespace {
// The packages of every SaveGame Blueprint: a Blueprint whose native parent is SaveGame or a class made from it.
TSet<FName> SaveGamePackages(IAssetRegistry &Registry) {
  FARFilter Filter;
  MCP_AR_FILTER_ADD_CLASS(Filter, UBlueprint::StaticClass());
  TArray<FAssetData> Assets;
  Registry.GetAssets(Filter, Assets);
  TSet<FName> Out;
  for (const FAssetData &Asset : Assets) {
    const FString Parent = FPackageName::ExportTextPathToObjectPath(Asset.GetTagValueRef<FString>(FBlueprintTags::NativeParentClassPath));
    const UClass *Native = Parent.IsEmpty() ? nullptr : FindObject<UClass>(nullptr, *Parent);
    if (Native && Native->IsChildOf(USaveGame::StaticClass())) {
      Out.Add(Asset.PackageName);
    }
  }
  return Out;
}

// The text an input pin gets: its literal, or Class's own variable read straight into it. False when something else
// decides it (a function's input, a computed name): such a call's slot is not known.
bool PinText(const UEdGraphPin *Pin, const UClass *Class, FString &Out) {
  if (!Pin || Pin->LinkedTo.Num() == 0) {
    Out = Pin ? Pin->DefaultValue : FString();
    return Pin != nullptr;
  }
  const UK2Node_VariableGet *Get = Cast<UK2Node_VariableGet>(Pin->LinkedTo[0]->GetOwningNode());
  const FProperty *Property = Get && Get->VariableReference.IsSelfContext() && Class ? Class->FindPropertyByName(Get->GetVarName()) : nullptr;
  if (!Property) {
    return false;
  }
  Out = Export(*Property, Class->GetDefaultObject());
  return true;
}

// The SaveGame class a call writes (the object on its SaveGameObject pin), or casts what it loads to. Null when the
// graph does not say (an object of the base SaveGame class).
UClass *SaveClassOf(const UK2Node_CallFunction &Call, bool bSave) {
  UClass *Found = nullptr;
  if (bSave) {
    const UEdGraphPin *Object = Call.FindPin(TEXT("SaveGameObject"));
    Found = Object && Object->LinkedTo.Num() > 0 ? Cast<UClass>(Object->LinkedTo[0]->PinType.PinSubCategoryObject.Get()) : nullptr;
  } else if (const UEdGraphPin *Loaded = Call.GetReturnValuePin()) {
    for (const UEdGraphPin *To : Loaded->LinkedTo) {
      const UK2Node_DynamicCast *CastNode = To ? Cast<UK2Node_DynamicCast>(To->GetOwningNode()) : nullptr;
      Found = CastNode && CastNode->TargetType ? CastNode->TargetType.Get() : Found;
    }
  }
  return Found && Found != USaveGame::StaticClass() ? Found : nullptr;
}

// Blueprint's uses of Slot under UserIndex, merged into one row per SaveGame class.
void ReadUses(UBlueprint &Blueprint, const FString &Slot, int32 UserIndex, TArray<FSlotUse> &Out) {
  TArray<UEdGraph *> Graphs;
  Blueprint.GetAllGraphs(Graphs);
  for (const UEdGraph *Graph : Graphs) {
    for (const UEdGraphNode *Node : Graph ? Graph->Nodes : TArray<UEdGraphNode *>()) {
      const UK2Node_CallFunction *Call = Cast<UK2Node_CallFunction>(Node);
      const UFunction *Fn = Call ? Call->GetTargetFunction() : nullptr;
      const bool bSave = Fn && Fn->GetFName() == GET_FUNCTION_NAME_CHECKED(UGameplayStatics, SaveGameToSlot);
      if (!Fn || Fn->GetOwnerClass() != UGameplayStatics::StaticClass() || (!bSave && Fn->GetFName() != GET_FUNCTION_NAME_CHECKED(UGameplayStatics, LoadGameFromSlot))) {
        continue;
      }
      FString Name, Index;
      if (!PinText(Call->FindPin(TEXT("SlotName")), Blueprint.GeneratedClass, Name) || !PinText(Call->FindPin(TEXT("UserIndex")), Blueprint.GeneratedClass, Index) ||
          Name != Slot || FCString::Atoi(*Index) != UserIndex) {
        continue;
      }
      UClass *Class = SaveClassOf(*Call, bSave);
      FSlotUse *Row = Out.FindByPredicate([&](const FSlotUse &U) { return U.Blueprint == &Blueprint && U.SaveClass == Class; });
      Row = Row ? Row : &Out.Add_GetRef(FSlotUse{&Blueprint, Class});
      (bSave ? Row->bSaves : Row->bLoads) = true;
    }
  }
}
} // namespace

TArray<FSlotUse> SlotUses(const FString &Slot, int32 UserIndex, const UBlueprint *Except) {
  IAssetRegistry &Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
  TSet<FName> Users;
  for (const FName &Package : SaveGamePackages(Registry)) {
    TArray<FName> Referencers;
    Registry.GetReferencers(Package, Referencers, UE::AssetRegistry::EDependencyCategory::Package, UE::AssetRegistry::EDependencyQuery::Hard);
    Users.Append(Referencers);
  }
  TArray<FSlotUse> Out;
  for (const FName &Package : Users) {
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPackageName(Package, Assets);
    for (const FAssetData &Asset : Assets) {
      // Only Blueprint assets are loaded: a level's own Blueprint is not read, since that would load the level.
      const UClass *AssetClass = Asset.GetClass();
      UBlueprint *Blueprint = AssetClass && AssetClass->IsChildOf(UBlueprint::StaticClass()) ? Cast<UBlueprint>(Asset.GetAsset()) : nullptr;
      if (Blueprint && Blueprint != Except) {
        ReadUses(*Blueprint, Slot, UserIndex, Out);
      }
    }
  }
  return Out;
}

FString DescribeUse(const FSlotUse &Use) {
  const TCHAR *Does = Use.bSaves && Use.bLoads ? TEXT("saves and loads") : Use.bSaves ? TEXT("saves") : TEXT("loads");
  return FString::Printf(TEXT("%s %s it%s"), *Use.Blueprint->GetOutermost()->GetName(), Does,
                         Use.SaveClass ? *FString::Printf(TEXT(" with %s"), *Use.SaveClass->GetOutermost()->GetName()) : TEXT(" (its SaveGame class is not on its graph)"));
}
} // namespace McpSaveSystem
