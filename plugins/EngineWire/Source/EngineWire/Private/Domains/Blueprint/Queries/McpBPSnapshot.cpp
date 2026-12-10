#include "Domains/Blueprint/McpBPSnapshot.h"

#include "Domains/Blueprint/McpBPActionContext.h"
#include "Domains/BlueprintGraph/Code/McpGraphCode.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_Event.h"
#include "K2Node_FunctionEntry.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"

#include "Blueprint/UserWidget.h"
#include "Engine/Blueprint.h"
#include "Engine/SimpleConstructionScript.h"

namespace McpBlueprintHandlers {
static void FEngineWire_AppendPinsJson(
    const TArray<TSharedPtr<FUserPinInfo>> &Pins,
    TArray<TSharedPtr<FJsonValue>> &Out) {
  for (const TSharedPtr<FUserPinInfo> &PinInfo : Pins) {
    if (!PinInfo.IsValid()) {
      continue;
    }
    const FString PinName = PinInfo->PinName.ToString();
    if (PinName.IsEmpty()) {
      continue;
    }
    TSharedPtr<FJsonObject> PinJson = McpHandlerUtils::CreateResultObject();
    PinJson->SetStringField(TEXT("name"), PinName);
    PinJson->SetStringField(
        TEXT("type"), McpBlueprintUtils::DescribePinType(PinInfo->PinType));
    Out.Add(MakeShared<FJsonValueObject>(PinJson));
  }
}

static void
FEngineWire_CollectEventPins(UK2Node *Node,
                                      TArray<TSharedPtr<FJsonValue>> &Out) {
  if (!Node) {
    return;
  }

  if (UK2Node_CustomEvent *CustomEvent = Cast<UK2Node_CustomEvent>(Node)) {
    FEngineWire_AppendPinsJson(CustomEvent->UserDefinedPins, Out);
  } else if (UK2Node_FunctionEntry *FunctionEntry =
                 Cast<UK2Node_FunctionEntry>(Node)) {
    FEngineWire_AppendPinsJson(FunctionEntry->UserDefinedPins, Out);
  }
}

static TArray<TSharedPtr<FJsonValue>>
FEngineWire_CollectBlueprintEvents(UBlueprint *Blueprint) {
  TArray<TSharedPtr<FJsonValue>> Out;
  if (!Blueprint) {
    return Out;
  }

  auto AppendEvent = [&](const FString &EventName, const FString &EventType,
                         UK2Node *SourceNode) {
    TSharedPtr<FJsonObject> EventJson = McpHandlerUtils::CreateResultObject();
    EventJson->SetStringField(TEXT("name"), EventName);
    EventJson->SetStringField(TEXT("eventType"), EventType);
    // The name read_graph_as_code and write_graph_from_code give this event (Collision|EventHit for ReceiveHit).
    EventJson->SetStringField(TEXT("entry"), McpGraphCode::EntryName(McpGraphCode::TypeIdOf(SourceNode)));

    TArray<TSharedPtr<FJsonValue>> Params;
    FEngineWire_CollectEventPins(SourceNode, Params);
    if (Params.Num() > 0) {
      EventJson->SetArrayField(TEXT("parameters"), Params);
    }

    Out.Add(MakeShared<FJsonValueObject>(EventJson));
  };

  for (UEdGraph *Graph : Blueprint->UbergraphPages) {
    if (!Graph) {
      continue;
    }

    for (UEdGraphNode *Node : Graph->Nodes) {
      if (UK2Node_CustomEvent *CustomEvent = Cast<UK2Node_CustomEvent>(Node)) {
        AppendEvent(CustomEvent->CustomFunctionName.ToString(), TEXT("custom"),
                    CustomEvent);
      } else if (UK2Node_Event *K2Event = Cast<UK2Node_Event>(Node)) {
        AppendEvent(K2Event->GetFunctionName().ToString(),
                    K2Event->GetClass()->GetName(), K2Event);
      }
    }
  }

  return Out;
}

namespace {
// Blueprint kind as a stable lowercase string: the declared type first, then a
// Widget Blueprint detected through its generated class. Every accessor is
// null-checked so a half-constructed asset answers "unknown" instead of crashing.
FString FEngineWire_DescribeBlueprintType(UBlueprint *Blueprint) {
  if (!Blueprint) {
    return TEXT("unknown");
  }
  switch (Blueprint->BlueprintType) {
    case BPTYPE_FunctionLibrary:
      return TEXT("functionLibrary");
    case BPTYPE_Interface:
      return TEXT("interface");
    case BPTYPE_MacroLibrary:
      return TEXT("macroLibrary");
    case BPTYPE_LevelScript:
      return TEXT("levelScript");
    case BPTYPE_Const:
      return TEXT("const");
    default:
      break;
  }
  if (Blueprint->GeneratedClass &&
      Blueprint->GeneratedClass->IsChildOf(UUserWidget::StaticClass())) {
    return TEXT("widget");
  }
  return TEXT("normal");
}
} // namespace

TSharedPtr<FJsonObject>
FEngineWire_BuildBlueprintSnapshot(UBlueprint *Blueprint,
                                            const FString &NormalizedPath) {
  if (!Blueprint) {
    return McpHandlerUtils::CreateResultObject();
  }

  TSharedPtr<FJsonObject> Snapshot = McpHandlerUtils::CreateResultObject();
  TArray<TSharedPtr<FJsonValue>> Variables =
      McpBlueprintUtils::CollectBlueprintVariables(Blueprint);
  TSharedPtr<FJsonObject> Defaults =
      FEngineWire_CollectBlueprintDefaults(Blueprint, Variables);
  Snapshot->SetStringField(TEXT("blueprintPath"), NormalizedPath);
  Snapshot->SetStringField(TEXT("assetPath"), Blueprint->GetPathName());
  Snapshot->SetStringField(TEXT("parentClass"),
                           Blueprint->ParentClass ? Blueprint->ParentClass->GetPathName() : FString());

  // Blueprint identity and compile health, all cheap reads. Each field is
  // defensive: a half-created asset answers with what it has instead of
  // dereferencing a null class, script, or graph.
  Snapshot->SetStringField(
      TEXT("generatedClass"),
      Blueprint->GeneratedClass ? Blueprint->GeneratedClass->GetPathName()
                                : FString());
  Snapshot->SetStringField(TEXT("blueprintType"),
                           FEngineWire_DescribeBlueprintType(Blueprint));
  Snapshot->SetNumberField(
      TEXT("scsNodeCount"),
      Blueprint->SimpleConstructionScript
          ? Blueprint->SimpleConstructionScript->GetAllNodes().Num()
          : 0);
  McpAppendBlueprintScsComponents(Blueprint, Snapshot); // components beside scsNodeCount
  const FString StatusName = McpEnumName(Blueprint->Status);
  const FString CompileStatus = StatusName.IsEmpty() ? FString(TEXT("unknown")) : StatusName;
  Snapshot->SetStringField(TEXT("compileStatus"), CompileStatus);
  Snapshot->SetBoolField(TEXT("hasCompileErrors"),
                         Blueprint->Status == BS_Error);

  // Graph census: function and ubergraph (event) graph names plus node counts,
  // so a caller can size a Blueprint without walking its graphs itself.
  TArray<TSharedPtr<FJsonValue>> FunctionGraphs;
  for (UEdGraph *Graph : Blueprint->FunctionGraphs) {
    if (!Graph) {
      continue;
    }
    TSharedPtr<FJsonObject> GraphObj = McpHandlerUtils::CreateResultObject();
    GraphObj->SetStringField(TEXT("name"), Graph->GetName());
    GraphObj->SetNumberField(TEXT("nodeCount"), Graph->Nodes.Num());
    FunctionGraphs.Add(MakeShared<FJsonValueObject>(GraphObj));
  }
  Snapshot->SetArrayField(TEXT("functionGraphs"), FunctionGraphs);

  TArray<TSharedPtr<FJsonValue>> EventGraphs;
  for (UEdGraph *Graph : Blueprint->UbergraphPages) {
    if (!Graph) {
      continue;
    }
    TSharedPtr<FJsonObject> GraphObj = McpHandlerUtils::CreateResultObject();
    GraphObj->SetStringField(TEXT("name"), Graph->GetName());
    GraphObj->SetNumberField(TEXT("nodeCount"), Graph->Nodes.Num());
    EventGraphs.Add(MakeShared<FJsonValueObject>(GraphObj));
  }
  Snapshot->SetArrayField(TEXT("eventGraphs"), EventGraphs);

  Snapshot->SetArrayField(TEXT("variables"), Variables);
  Snapshot->SetArrayField(
      TEXT("functions"),
      McpBlueprintUtils::CollectBlueprintFunctions(Blueprint));
  Snapshot->SetArrayField(
      TEXT("events"), FEngineWire_CollectBlueprintEvents(Blueprint));
  Snapshot->SetObjectField(TEXT("defaults"), Defaults);

  // Aggregate metadata by variable for compatibility with legacy responses.
  TSharedPtr<FJsonObject> MetadataRoot = McpHandlerUtils::CreateResultObject();
  for (const TSharedPtr<FJsonValue> &VariableValue : Variables) {
    if (!VariableValue.IsValid() || VariableValue->Type != EJson::Object) {
      continue;
    }
    const TSharedPtr<FJsonObject> VariableObj = VariableValue->AsObject();
    if (!VariableObj.IsValid() || !VariableObj->HasField(TEXT("metadata"))) {
      continue;
    }

    FString VariableName;
    const TSharedPtr<FJsonObject> MetaJson = VariableObj->GetObjectField(TEXT("metadata"));
    if (VariableObj->TryGetStringField(TEXT("name"), VariableName) &&
        !VariableName.IsEmpty() && MetaJson.IsValid()) {
      MetadataRoot->SetObjectField(VariableName, MetaJson);
    }
  }
  if (MetadataRoot->Values.Num() > 0) {
    Snapshot->SetObjectField(TEXT("metadata"), MetadataRoot);
  }
  return Snapshot;
}
} // namespace McpBlueprintHandlers
