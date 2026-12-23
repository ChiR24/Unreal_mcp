// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpOwnTransaction.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Dom/JsonObject.h"
#include "Misc/Change.h"
#include "Misc/EngineVersionComparison.h"
#include "Misc/ITransaction.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

#if MCP_HAS_PACKAGE_METADATA_STRUCT
namespace {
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
} // namespace
#endif

bool UEngineWireSubsystem::HandleSetMetadata(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString SafeAssetPath;
  if (!McpReadAssetPathOrReply(this, Socket, RequestId, Payload, SafeAssetPath))
    return true;

  const TSharedPtr<FJsonObject> *MetadataObjPtr = nullptr;
  if (!Payload->TryGetObjectField(TEXT("metadata"), MetadataObjPtr) ||
      !MetadataObjPtr) {
    // Treat missing/empty metadata as a no-op success; nothing to write.
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("assetPath"), SafeAssetPath);
    Resp->SetNumberField(TEXT("updatedKeys"), 0);
    SendAutomationResponse(Socket, RequestId, true,
                           TEXT("No metadata provided; no-op"), Resp,
                           FString());
    return true;
  }

  UObject *Asset = McpLoadAsset(SafeAssetPath);
  if (!Asset) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Failed to load asset"),
                        TEXT("LOAD_FAILED"));
    return true;
  }

  UPackage *Package = Asset->GetOutermost();
  if (!Package) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Failed to resolve package for asset"),
                        TEXT("PACKAGE_NOT_FOUND"));
    return true;
  }
  if (McpSafeOperations::IsEngineContentPackage(Package->GetName())) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Engine content is not changed: duplicate the asset into /Game and tag the copy."),
                        TEXT("ENGINE_CONTENT"));
    return true;
  }

  // GetMetaData returns the metadata object that is owned by this package.
  // UE 5.0 uses UMetaData*, UE 5.6+ uses FMetaData&
#if MCP_HAS_PACKAGE_METADATA_STRUCT
  FMetaData& Meta = Package->GetMetaData();
#else
  UMetaData* Meta = Package->GetMetaData();
#endif

  const TSharedPtr<FJsonObject> &MetadataObj = *MetadataObjPtr;
  int32 UpdatedCount = 0;
  // Values are gathered first so Modify() can run once, before any write, and only when something is written.
  TArray<TPair<FString, FString>> ToWrite;

  for (const auto &Kvp : MetadataObj->Values) {
    const FString Key(*Kvp.Key);
    const TSharedPtr<FJsonValue> &Val = Kvp.Value;

    FString ValueString;
    if (!Val.IsValid() || Val->IsNull()) {
      continue;
    }
    switch (Val->Type) {
    case EJson::String:
      ValueString = Val->AsString();
      break;
    case EJson::Number:
      ValueString = LexToString(Val->AsNumber());
      break;
    case EJson::Boolean:
      ValueString = Val->AsBool() ? TEXT("true") : TEXT("false");
      break;
    default:
      // For arrays/objects, store a compact JSON string
      {
        FString JsonOut;
        const TSharedRef<TJsonWriter<>> Writer =
            TJsonWriterFactory<>::Create(&JsonOut);
        FJsonSerializer::Serialize(Val, TEXT(""), Writer);
        ValueString = JsonOut;
      }
      break;
    }

    if (!ValueString.IsEmpty()) {
      ToWrite.Emplace(Key, ValueString);
    }
  }

  if (ToWrite.Num() > 0) {
    // SetDirtyFlag alone left no undo entry and no change-journal record (both hang off Modify()),
    // and Modify() records only into an open transaction, which a request does not open: the write
    // is one step of its own. The asset is Modify()'d so the edit is journaled against it; before
    // 5.6 the metadata is its own UObject and is Modify()'d too so its values undo. From 5.6 it is
    // a plain struct on the package, which the step holds as an FMcpMetaDataChange instead.
    FMcpOwnTransaction Step(FText::FromString(TEXT("Set Asset Metadata")));
    Asset->Modify();
#if !MCP_HAS_PACKAGE_METADATA_STRUCT
    Meta->Modify();
#else
    FMcpObjectMetaData Before = HeldMetaData(Meta, Asset);
#endif
    for (const TPair<FString, FString> &Entry : ToWrite) {
#if MCP_HAS_PACKAGE_METADATA_STRUCT
      Meta.SetValue(Asset, *Entry.Key, *Entry.Value);
#else
      Meta->SetValue(Asset, *Entry.Key, *Entry.Value);
#endif
      ++UpdatedCount;
    }
#if MCP_HAS_PACKAGE_METADATA_STRUCT
    if (GUndo) {
      GUndo->StoreUndo(Asset, MakeUnique<FMcpMetaDataChange>(MoveTemp(Before), HeldMetaData(Meta, Asset)));
    }
#endif
    Asset->MarkPackageDirty();
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("assetPath"), SafeAssetPath);
  // set_tags sends its tags on as entries: its reply counts them under the name its contract gives.
  Resp->SetNumberField(Payload->HasField(TEXT("tags")) ? TEXT("appliedTags") : TEXT("updatedKeys"), UpdatedCount);

  // Add verification data
  McpHandlerUtils::AddVerification(Resp, Asset);

  SendAutomationResponse(Socket, RequestId, true,
                         TEXT("Asset metadata updated"), Resp, FString());
  return true;
}

bool UEngineWireSubsystem::HandleGetMetadata(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString AssetPath;
  if (!McpReadAssetPathOrReply(this, Socket, RequestId, Payload, AssetPath))
    return true;

  UObject *Asset = McpLoadAsset(AssetPath);
  if (!Asset) {
    SendAutomationError(Socket, RequestId,
                        TEXT("Failed to load asset"),
                        TEXT("LOAD_FAILED"));
    return true;
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("assetPath"), AssetPath);

  // 1. Asset Registry Tags
  Resp->SetObjectField(TEXT("tags"), McpAssetRegistryTagsToJson(FAssetData(Asset)));

  // 2. Package Metadata information
  UPackage *Package = Asset->GetOutermost();
  if (Package) {

#if MCP_HAS_PACKAGE_METADATA_STRUCT
    const TMap<FName, FString> *ObjectMeta = FMetaData::GetMapForObject(Asset);
#else
    UMetaData* Meta = Package->GetMetaData();
    const TMap<FName, FString> *ObjectMeta = Meta->GetMapForObject(Asset);
#endif
    if (ObjectMeta) {
      TSharedPtr<FJsonObject> MetaObj = McpHandlerUtils::CreateResultObject();
      for (const auto &Entry : *ObjectMeta) {
        MetaObj->SetStringField(Entry.Key.ToString(), Entry.Value);
      }
      Resp->SetObjectField(TEXT("metadata"), MetaObj);
    }
  }

  SendAutomationResponse(Socket, RequestId, true, TEXT("Metadata retrieved"),
                         Resp, FString());
  return true;
}
