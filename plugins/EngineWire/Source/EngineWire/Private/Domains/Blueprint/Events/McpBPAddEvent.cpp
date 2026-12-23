#include "Domains/Blueprint/McpBPActionContext.h"
#include "Foundation/GraphLayout/McpGraphOverlap.h"
#include "EdGraphSchema_K2.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPActorBinding.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Engine/Blueprint.h"
#include "Kismet2/BlueprintEditorUtils.h"

namespace McpBlueprintHandlers {
UEdGraph *FindBlueprintEventGraph(UBlueprint *BP, const FString &GraphName,
                                  FString &OutError) {
  if (GraphName.IsEmpty()) {
    return FBlueprintEditorUtils::FindEventGraph(BP);
  }
  TArray<FString> Pages;
  for (UEdGraph *Page : BP->UbergraphPages) {
    if (Page && Page->GetName().Equals(GraphName, ESearchCase::IgnoreCase)) {
      return Page;
    }
    if (Page) {
      Pages.Add(Page->GetName());
    }
  }
  OutError = FString::Printf(
      TEXT("Event graph '%s' not found; events live in an event graph page. This Blueprint's pages: %s"),
      *GraphName, Pages.Num() > 0 ? *FString::Join(Pages, TEXT(", ")) : TEXT("<none>"));
  return nullptr;
}

bool HandleBlueprintAddEvent(const FBlueprintActionContext &Context) {
  MCP_BLUEPRINT_ACTION_LOCALS(Context);
  if (ActionMatchesPattern(TEXT("add_event"))) {
    FString Path = RequireBlueprintPath(Context, TEXT("blueprint_add_event"));
    if (Path.IsEmpty()) {
      return true;
    }

    FString EventType;
    LocalPayload->TryGetStringField(TEXT("eventType"), EventType);
    FString CustomName;
    LocalPayload->TryGetStringField(TEXT("customEventName"), CustomName);
    if (CustomName.IsEmpty()) {
      // The schema documents `eventName` as "Custom event name" too. Only a
      // componentName turns eventName into a delegate name (component-bound
      // branch below); otherwise it names the custom event, instead of the
      // request silently producing a generic Event_<guid>.
      FString ComponentNameProbe;
      LocalPayload->TryGetStringField(TEXT("componentName"), ComponentNameProbe);
      if (ComponentNameProbe.IsEmpty()) {
        LocalPayload->TryGetStringField(TEXT("eventName"), CustomName);
      }
    }
    const TArray<TSharedPtr<FJsonValue>> *ParamsField = nullptr;
    LocalPayload->TryGetArrayField(TEXT("parameters"), ParamsField);
    TArray<TSharedPtr<FJsonValue>> Params =
        (ParamsField && ParamsField->Num() > 0)
            ? *ParamsField
            : TArray<TSharedPtr<FJsonValue>>();


    FString Normalized;
    UBlueprint *BP = LoadBlueprintOrReply(Context, Path, Normalized);
    const FString RegistryKey = !Normalized.IsEmpty() ? Normalized : Path;
    if (!BP) {
      return true;
    }

    UE_LOG(LogEngineWireSubsystem, Log,
           TEXT("HandleBlueprintAction: blueprint_add_event begin Path=%s "
                "RequestId=%s"),
           *RegistryKey, *RequestId);

    // graphName picks the event graph page; it used to be ignored.
    FString GraphName;
    LocalPayload->TryGetStringField(TEXT("graphName"), GraphName);
    FString GraphError;
    UEdGraph *EventGraph = FindBlueprintEventGraph(BP, GraphName, GraphError);
    if (!GraphError.IsEmpty()) {
      Bridge.SendAutomationError(RequestingSocket, RequestId, GraphError,
                                 TEXT("GRAPH_NOT_FOUND"));
      return true;
    }
    if (!EventGraph) {
      EventGraph = FBlueprintEditorUtils::CreateNewGraph(
          BP, TEXT("EventGraph"), UEdGraph::StaticClass(),
          UEdGraphSchema_K2::StaticClass());
      if (EventGraph) {
        FBlueprintEditorUtils::AddUbergraphPage(BP, EventGraph);
      }
    }

    if (!EventGraph) {
      Bridge.SendAutomationError(RequestingSocket, RequestId,
                             TEXT("Failed to create event graph"),
                             TEXT("GRAPH_UNAVAILABLE"));
      return true;
    }

    // Read node position. posX/posY are the canonical schema params; fall back
    // to location.{x,y} then top-level x/y for raw/legacy callers. The old
    // GetIntegerField path returned 0 on absent keys, so every event piled at
    // (0,0). posX/posY take precedence.
    double PX = 0.0;
    double PY = 0.0;
    bool bHasX = Payload->TryGetNumberField(TEXT("posX"), PX);
    bool bHasY = Payload->TryGetNumberField(TEXT("posY"), PY);
    if (!bHasX || !bHasY) {
      const TSharedPtr<FJsonObject> *LocObj = nullptr;
      if (Payload->TryGetObjectField(TEXT("location"), LocObj) && LocObj &&
          LocObj->IsValid()) {
        if (!bHasX) {
          bHasX = (*LocObj)->TryGetNumberField(TEXT("x"), PX);
        }
        if (!bHasY) {
          bHasY = (*LocObj)->TryGetNumberField(TEXT("y"), PY);
        }
      }
    }
    if (!bHasX) {
      Payload->TryGetNumberField(TEXT("x"), PX);
    }
    if (!bHasY) {
      Payload->TryGetNumberField(TEXT("y"), PY);
    }
    const int32 EventPosX = static_cast<int32>(PX);
    const int32 EventPosY = static_cast<int32>(PY);
    // No position named: the event goes to the first free slot, not onto whatever already sits at (0, 0).
    const bool bAutoPlace = McpGraphLayout::NamesNoPosition(Payload) && !Payload->HasField(TEXT("location"));

    // CustomEvent, as the contract's own example had it, was looked for among the parent class's events. It and the node's
    // class are matched whole: a parent class can declare an event whose own name ends so (OnDoorCustomEvent).
    const bool bNamesCustom = EventType.IsEmpty() || EventType.Equals(TEXT("CustomEvent"), ESearchCase::IgnoreCase) ||
                              EventType.Equals(TEXT("K2Node_CustomEvent"), ESearchCase::IgnoreCase);
    const FString FinalType = bNamesCustom ? TEXT("custom") : EventType;
    const bool bIsCustomEvent =
        FinalType.Equals(TEXT("custom"), ESearchCase::IgnoreCase);

    // Component-bound events fire when a component's multicast delegate (e.g.
    // OnComponentBeginOverlap on a SphereComponent) broadcasts. Previously
    // callers asking for K2Node_ComponentBoundEvent fell through to the custom
    // branch and got a generic Event_<guid> with no delegate binding, so the
    // event was effectively dead. Detect the request explicitly: any caller
    // that passes a componentName plus a delegate eventName (or explicitly
    // sets nodeType / eventType to K2Node_ComponentBoundEvent /
    // ComponentBoundEvent) goes through the dedicated branch below.
    FString ComponentName;
    LocalPayload->TryGetStringField(TEXT("componentName"), ComponentName);
    FString DelegateEventName;
    LocalPayload->TryGetStringField(TEXT("eventName"), DelegateEventName);
    FString NodeTypeHint;
    LocalPayload->TryGetStringField(TEXT("nodeType"), NodeTypeHint);
    const FString NodeTypeLower = NodeTypeHint.ToLower();
    const FString EventTypeLower = FinalType.ToLower();
    // An explicit hint (nodeType / eventType naming ComponentBoundEvent) signals
    // intent on its own; otherwise infer the request from a componentName paired
    // with a delegate eventName. Detecting the explicit hint independently means a
    // caller who names ComponentBoundEvent but omits componentName/eventName is
    // still routed here and gets a clear validation error, rather than silently
    // falling through to the custom-event branch and producing a dead
    // Event_<guid>.
    const bool bExplicitComponentBoundHint =
        NodeTypeLower.Contains(TEXT("componentboundevent")) ||
        EventTypeLower.Contains(TEXT("componentboundevent"));
    const bool bIsComponentBoundRequest =
        bExplicitComponentBoundHint ||
        (!ComponentName.IsEmpty() && !DelegateEventName.IsEmpty());

    if (bIsComponentBoundRequest) {
      return McpBlueprintAddEventComponentBound(
          Context, BP, EventGraph, EventPosX, EventPosY, RegistryKey,
          ComponentName, DelegateEventName, FinalType, Params, bAutoPlace);
    }
    // A name an implemented interface or the parent class already declares as an event is that event: a custom
    // event under it collided with it, and the Blueprint stopped compiling ("more than one function").
    const bool bInheritedEvent = bIsCustomEvent && !CustomName.IsEmpty() && McpFindOverridableEvent(BP, CustomName, /*bEditorNames=*/false);
    if (bIsCustomEvent && !bInheritedEvent) {
      return McpBlueprintAddEventCustom(Context, BP, EventGraph, EventPosX,
                                        EventPosY, RegistryKey, FinalType,
                                        CustomName, Params, bAutoPlace);
    }
    return McpBlueprintAddEventStandard(Context, BP, EventGraph, EventPosX,
                                        EventPosY, RegistryKey,
                                        bInheritedEvent ? CustomName : FinalType, Params, bAutoPlace);
  }

  return false;
}
} // namespace McpBlueprintHandlers
