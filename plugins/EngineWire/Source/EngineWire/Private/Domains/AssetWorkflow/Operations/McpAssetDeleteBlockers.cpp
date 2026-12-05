// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Operations/McpAssetDeleteBlockers.h"

#include "AssetDeleteModel.h"

namespace
{
constexpr int32 McpDeleteBlockerRounds = 8;
constexpr int32 McpDeleteBlockerNames = 5;

// What holds a pending delete from outside the batch: objects referencing it in memory whose package is not itself
// being deleted (undo excluded: a delete clears the undo buffer's hold, as the engine's own dialog does), then packages
// outside the batch that reference it on disk. A reference from another asset of the batch holds nothing: it goes too.
TArray<FString> McpOutsideHolders(const FPendingDelete &Pending, const FAssetDeleteModel &Model)
{
  TArray<FString> Holders;
  for (const FReferencerInformation &Reference : Pending.MemoryReferences.ExternalReferences)
  {
    const UObject *Referencer = Reference.Referencer;
    if (Referencer && !Model.IsAssetInPendingDeletes(Referencer->GetOutermost()->GetFName()))
    {
      Holders.AddUnique(Referencer->GetPathName());
    }
  }
  for (const FName Package : Pending.DiskReferences)
  {
    if (!Model.IsAssetInPendingDeletes(Package))
    {
      Holders.AddUnique(Package.ToString());
    }
  }
  if (Holders.Num() > McpDeleteBlockerNames)
  {
    Holders.SetNum(McpDeleteBlockerNames);
  }
  return Holders;
}
} // namespace

TArray<FMcpDeleteBlocker> McpTakeOutDeleteBlockers(TArray<UObject *> &Objects)
{
  TArray<FMcpDeleteBlocker> Blockers;
  for (int32 Round = 0; Round < McpDeleteBlockerRounds && Objects.Num() > 0; ++Round)
  {
    FAssetDeleteModel Model(Objects);
    while (Model.GetState() != FAssetDeleteModel::Finished)
    {
      Model.Tick(0.f);
    }
    if (Model.CanDelete())
    {
      break;
    }
    bool bTookOut = false;
    for (const TSharedPtr<FPendingDelete> &Pending : *Model.GetPendingDeletedAssets())
    {
      UObject *Object = Pending.IsValid() ? Pending->GetObject() : nullptr;
      if (!Object || (!Pending->IsReferencedInMemoryByNonUndo() && Pending->RemainingDiskReferences <= 0))
      {
        continue;
      }
      TArray<FString> Holders = McpOutsideHolders(*Pending, Model);
      if (Holders.Num() == 0)
      {
        continue; // held only by assets that are deleted with it
      }
      Blockers.Add({Object->GetPathName(), MoveTemp(Holders)});
      Objects.Remove(Object);
      bTookOut = true;
    }
    if (!bTookOut)
    {
      break; // the model refuses for a reason no single asset carries: left to the delete to report
    }
  }
  return Blockers;
}
