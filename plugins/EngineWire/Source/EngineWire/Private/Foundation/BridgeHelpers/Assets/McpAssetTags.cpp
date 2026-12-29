// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Assets/McpAssetTags.h"

#include "CoreGlobals.h"
#include "Misc/Change.h"
#include "Misc/ITransaction.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#if MCP_HAS_PACKAGE_METADATA_STRUCT
namespace AssetTagParts { // named: a unity blob merges files, and anonymous helper names collide
using FMcpObjectMetaData = TOptional<TMap<FName, FString>>;

// The asset's own metadata entry, unset when it has none.
FMcpObjectMetaData HeldMetaData(FMetaData &Meta, const UObject *Asset) {
  const TMap<FName, FString> *Values = Meta.ObjectMetaDataMap.Find(FSoftObjectPath(Asset));
  return Values ? FMcpObjectMetaData(*Values) : FMcpObjectMetaData();
}

// From 5.6 package metadata is a plain struct on the package: the asset's saved state in an undo step does not hold
// it, and the package's serialization leaves it out. The asset's entry before and after the write goes into the step
// as a change that undo and redo apply.
class FMcpMetaDataChange final : public FCommandChange {
public:
  FMcpMetaDataChange(FMcpObjectMetaData InBefore, FMcpObjectMetaData InAfter)
      : Before(MoveTemp(InBefore)), After(MoveTemp(InAfter)) {}

  virtual void Apply(UObject *Object) override { Restore(Object, After); }
  virtual void Revert(UObject *Object) override { Restore(Object, Before); }
  virtual FString ToString() const override { return TEXT("Asset metadata"); }

private:
  static void Restore(UObject *Object, const FMcpObjectMetaData &Values) {
    FMetaData &Meta = Object->GetPackage()->GetMetaData();
    if (Values.IsSet()) {
      Meta.ObjectMetaDataMap.Add(FSoftObjectPath(Object), Values.GetValue());
    } else {
      Meta.ObjectMetaDataMap.Remove(FSoftObjectPath(Object));
    }
  }

  FMcpObjectMetaData Before;
  FMcpObjectMetaData After;
};
} // namespace AssetTagParts
#endif

void McpSetAssetTags(UObject &Asset, const TArray<TPair<FString, FString>> &Tags) {
#if MCP_HAS_PACKAGE_METADATA_STRUCT
  using namespace AssetTagParts;
  FMetaData &Meta = Asset.GetPackage()->GetMetaData();
  FMcpObjectMetaData Before = HeldMetaData(Meta, &Asset);
  for (const TPair<FString, FString> &Tag : Tags) {
    Meta.SetValue(&Asset, *Tag.Key, *Tag.Value);
  }
  if (GUndo) {
    GUndo->StoreUndo(&Asset, MakeUnique<FMcpMetaDataChange>(MoveTemp(Before), HeldMetaData(Meta, &Asset)));
  }
#else // the metadata is an object of its own, whose state the step holds
  UMetaData *Meta = Asset.GetPackage()->GetMetaData();
  Meta->Modify();
  for (const TPair<FString, FString> &Tag : Tags) {
    Meta->SetValue(&Asset, *Tag.Key, *Tag.Value);
  }
#endif
}

TMap<FName, FString> McpReadAssetTags(UObject &Asset) {
#if MCP_HAS_PACKAGE_METADATA_STRUCT
  const TMap<FName, FString> *Values = FMetaData::GetMapForObject(&Asset);
#else
  const TMap<FName, FString> *Values = Asset.GetPackage()->GetMetaData()->GetMapForObject(&Asset);
#endif
  return Values ? *Values : TMap<FName, FString>();
}
