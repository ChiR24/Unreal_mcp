// McpViewPin.cpp: a picture from another place that leaves the view where it was (screenshot's restoreView). In an editor
// somebody looks around in, the camera was put back by hand after each picture, or a capture camera set up beside it.
#include "Foundation/Viewport/McpViewPin.h"

#include "Dom/JsonObject.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

namespace McpViewBefore
{
namespace
{
TArray<FString> Holders;
FMcpViewPin Of; // the view as the first of them found it
FVector Location = FVector::ZeroVector;
FRotator Rotation = FRotator::ZeroRotator;
float ViewFov = 90.f;
float AngleFov = 90.f;
} // namespace

void Take(const FString& Holder, const TSharedPtr<FJsonObject>& Payload)
{
    // A call that moves nothing notes nothing: who looks around while it waits for its picture is not set back.
    const bool bMoves = Payload->HasField(TEXT("location")) || Payload->HasField(TEXT("rotation")) || Payload->HasField(TEXT("fov")) || Payload->HasField(TEXT("camera"));
    bool bRestore = false;
    FEditorViewportClient* const Client = bMoves && Payload->TryGetBoolField(TEXT("restoreView"), bRestore) && bRestore ? GetActiveEditorViewportClientForMcp() : nullptr;
    if (!Client)
    {
        return;
    }
    if (Holders.Num() == 0)
    {
        Of = FMcpViewPin(Client);
        Location = Client->GetViewLocation();
        Rotation = Client->GetViewRotation();
        ViewFov = Client->ViewFOV;
        AngleFov = Client->FOVAngle;
    }
    Holders.AddUnique(Holder);
}

void GiveBack(const FString& Holder)
{
    // All of them take it on the game thread.
    if (!IsInGameThread() || Holders.Remove(Holder) == 0 || Holders.Num() > 0 || !Of.Still())
    {
        return;
    }
    Of.Client->SetViewLocation(Location);
    Of.Client->SetViewRotation(Rotation);
    Of.Client->ViewFOV = ViewFov;
    Of.Client->FOVAngle = AngleFov;
    Of.Client->Invalidate();
}
} // namespace McpViewBefore
