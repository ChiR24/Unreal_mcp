#include "Domains/WidgetAuthoring/Support/McpWidgetTreeMutation.h"

#include "Components/CanvasPanelSlot.h"
#include "Components/Widget.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"

namespace WidgetAuthoringHelpers
{
FString ResolveParentSlotName(const TSharedPtr<FJsonObject>& Payload)
{
    if (!Payload.IsValid())
    {
        return FString();
    }
    return GetJsonStringField(Payload, TEXT("parentSlot"));
}

void ApplyPlacement(const TSharedPtr<FJsonObject>& Payload, UWidget* Widget)
{
    if (!Payload.IsValid() || !Widget)
    {
        return;
    }
    // index places it among its parent's children (0 first), as reparent_widget's does; left out, it goes last. A
    // widget meant for the top of a box took an add and a reparent.
    if (UPanelWidget* Parent = Payload->HasField(TEXT("index")) ? Widget->GetParent() : nullptr)
    {
        Parent->ShiftChild(FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("index"), 0)), 0, Parent->GetChildrenCount() - 1), Widget);
    }
    UCanvasPanelSlot* CanvasSlot = Cast<UCanvasPanelSlot>(Widget->Slot);
    if (!CanvasSlot)
    {
        // Non-canvas parents (boxes, grids) carry no pixel geometry of their own.
        return;
    }

    const bool bHasPosition =
        Payload->HasField(TEXT("positionX")) || Payload->HasField(TEXT("positionY"));
    const bool bHasSize = Payload->HasField(TEXT("sizeX")) || Payload->HasField(TEXT("sizeY"));
    if (!bHasPosition && !bHasSize)
    {
        return;
    }

    if (bHasPosition)
    {
        // An explicit pixel position only means what the caller wrote when the slot
        // is pinned to the top-left corner and aligned to its own origin. A size on
        // its own keeps the anchoring: re-pinning for it moved a centred spacer or
        // HUD piece into the corner.
        CanvasSlot->SetAnchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f));
        CanvasSlot->SetAlignment(FVector2D(0.0f, 0.0f));
        FVector2D Position = CanvasSlot->GetPosition();
        Position.X = static_cast<float>(GetJsonNumberField(Payload, TEXT("positionX"), Position.X));
        Position.Y = static_cast<float>(GetJsonNumberField(Payload, TEXT("positionY"), Position.Y));
        CanvasSlot->SetPosition(Position);
    }

    if (bHasSize)
    {
        FVector2D Size = CanvasSlot->GetSize();
        Size.X = static_cast<float>(GetJsonNumberField(Payload, TEXT("sizeX"), Size.X));
        Size.Y = static_cast<float>(GetJsonNumberField(Payload, TEXT("sizeY"), Size.Y));
        CanvasSlot->SetSize(Size);
        CanvasSlot->SetAutoSize(false);
    }
}
}
