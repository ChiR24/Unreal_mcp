// explain_visible: why an actor is not seen. Hidden flags (in the game and in the editor), editor-only actors, a hidden
// streaming level, components that draw nothing, then the view it is looked at from (the player's camera during Play,
// the editor viewport otherwise): draw distance, field of view, near clip, owner-only drawing, and burial in the floor.
#include "Domains/Debug/Explain/McpExplain.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PrimitiveComponent.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/Level.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Viewport/McpPlayerPicture.h"
#include "GameFramework/PlayerController.h"

namespace McpExplain
{
namespace
{
struct FView
{
    bool bValid = false;
    bool bPlay = false;
    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
    TOptional<FMatrix> Picture; // what it takes in (McpPlayerPicture.h); unset while the game's window has no size
    const AActor* ViewTarget = nullptr;
};

FView CurrentView(UWorld* World)
{
    FView View;
    View.bPlay = World && World->IsPlayInEditor();
    if (View.bPlay)
    {
        const APlayerController* Player = World->GetFirstPlayerController();
        if (Player && Player->PlayerCameraManager)
        {
            View.bValid = true;
            FMatrix Seen;
            if (McpPlayerPicture(World, Seen))
            {
                View.Picture = Seen;
            }
            View.Location = Player->PlayerCameraManager->GetCameraLocation();
            View.Rotation = Player->PlayerCameraManager->GetCameraRotation();
            View.ViewTarget = Player->GetPawn();
        }
        return View;
    }
    FEditorViewportClient* Client = GetActiveEditorViewportClientForMcp();
    if (Client && Client->IsPerspective()) // a flat view (top, front, side) looks from no point
    {
        View.bValid = true;
        View.Location = Client->GetViewLocation();
        View.Rotation = Client->GetViewRotation();
        View.Picture = McpViewportPicture(*Client);
    }
    return View;
}

TSharedPtr<FJsonObject> ActorCall(const TCHAR* Tool, const TCHAR* Action, const AActor* Actor)
{
    TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("actorName"), McpActorRef(Actor));
    return McpHandlerUtils::MakeExecuteCall(Tool, Action, Params);
}

// The components that draw: registered and visible, not hidden in the game during Play, and with something to draw: one
// with no mesh set (a Character's own Mesh starts so) has bounds of no size.
TArray<UPrimitiveComponent*> Drawn(AActor* Actor, const bool bPlay)
{
    TArray<UPrimitiveComponent*> Out;
    Actor->ForEachComponent<UPrimitiveComponent>(false, [&Out, bPlay](UPrimitiveComponent* Component) {
        if (Component->IsRegistered() && Component->IsVisible() && !(bPlay && Component->bHiddenInGame) &&
            Component->Bounds.SphereRadius > 0.f)
        {
            Out.Add(Component);
        }
    });
    return Out;
}

// Seen: sight lines from the camera on the Visibility channel to the centre of its bounds and to a 4 x 4 grid of cell
// centres spanning the bounds as the camera sees them (on the plane through the centre that faces the camera): stratified,
// so every part of what it shows is tried. Occluded only when every one is stopped by something else (the lowest cells
// of a piece resting on a floor meet the floor itself).
void CheckSightLines(FTree& Tree, AActor* Actor, const FBox& Bounds, const FView& View)
{
    constexpr int32 Cells = 4;
    const FVector Centre = Bounds.GetCenter();
    const FVector Extent = Bounds.GetExtent();
    const FVector Facing = (Centre - View.Location).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FMath::Abs(Facing.Z) > 0.99 ? FVector::ForwardVector : FVector::UpVector, Facing).GetSafeNormal();
    const FVector Rise = FVector::CrossProduct(Facing, Side);
    // How far the box reaches along an axis through its centre.
    const auto Reach = [&Extent](const FVector& Axis)
    {
        return FMath::Abs(Axis.X) * Extent.X + FMath::Abs(Axis.Y) * Extent.Y + FMath::Abs(Axis.Z) * Extent.Z;
    };
    TArray<FVector> Points = {Centre};
    for (int32 Row = 0; Row < Cells; ++Row)
    {
        for (int32 Column = 0; Column < Cells; ++Column)
        {
            const double Across = (Column + 0.5) / Cells * 2.0 - 1.0;
            const double Height = (Row + 0.5) / Cells * 2.0 - 1.0;
            Points.Add(Centre + Side * (Across * Reach(Side)) + Rise * (Height * Reach(Rise)));
        }
    }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpExplainSightLine), true, Actor);
    int32 Blocked = 0;
    const AActor* Blocker = nullptr;
    for (const FVector& Point : Points)
    {
        FHitResult Hit;
        if (Actor->GetWorld()->LineTraceSingleByChannel(Hit, View.Location, Point, ECC_Visibility, Params))
        {
            ++Blocked;
            Blocker = Blocker ? Blocker : Hit.GetActor();
        }
    }
    if (Blocked == Points.Num())
    {
        Tree.Fail(TEXT("sightLines"), TEXT("OCCLUDED"), FString::Printf(TEXT("Every sight line from the camera is blocked, first by '%s'."),
                                                                        Blocker ? *McpActorRef(Blocker) : TEXT("something without an actor")));
    }
    else
    {
        Tree.Pass(TEXT("sightLines"), FString::Printf(TEXT("%d of %d sight lines from the camera reach it."), Points.Num() - Blocked,
                                                      Points.Num()));
    }
}

void CheckView(FTree& Tree, AActor* Actor, const TArray<UPrimitiveComponent*>& Parts, const FView& View)
{
    if (!View.bValid)
    {
        Tree.Unknown(TEXT("view"), View.bPlay ? TEXT("The running game has no player camera to look from.") : TEXT("No level viewport is open in perspective, so there is no camera to look from (a top, front or side view has none)."));
        return;
    }
    // What it draws alone: a pawn that carries its camera reached the lens by the box of the camera itself, and read as
    // in view and nearer than the near clip plane wherever it was.
    const FBox Bounds = McpPlacement::DrawnBounds(*Actor);
    const double Distance = FMath::Sqrt(Bounds.ComputeSquaredDistanceToPoint(View.Location));
    for (const UPrimitiveComponent* Part : Parts)
    {
        if (Part->CachedMaxDrawDistance > 0.f && Distance > Part->CachedMaxDrawDistance)
        {
            Tree.Fail(TEXT("drawDistance"), TEXT("CULLED_BY_DISTANCE"),
                      FString::Printf(TEXT("%s stops drawing beyond %.0f units and the camera is %.0f away."), *Part->GetName(), Part->CachedMaxDrawDistance, Distance),
                      SetPropertyCall(Part, TEXT("LDMaxDrawDistance"), MakeShared<FJsonValueNumber>(0)));
            return;
        }
    }
    Tree.Pass(TEXT("drawDistance"), FString::Printf(TEXT("The camera is %.0f units away, inside every draw distance."), Distance));
    if (Distance < GNearClippingPlane)
    {
        Tree.Fail(TEXT("nearClip"), TEXT("INSIDE_NEAR_CLIP"), TEXT("The camera is inside it, nearer than the near clip plane."));
    }
    const FVector ToCenter = Bounds.GetCenter() - View.Location;
    if (!View.Picture.IsSet())
    {
        Tree.Unknown(TEXT("inView"), TEXT("The game's window has no size yet, so what its picture takes in is not known."));
    }
    else if (const TCHAR* Edge = McpPastPictureEdge(Bounds, View.Picture.GetValue()))
    {
        const double Angle = FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(View.Rotation.Vector(), ToCenter.GetSafeNormal())));
        Tree.Fail(TEXT("inView"), TEXT("OUT_OF_VIEW"),
                  FString::Printf(TEXT("All of it is outside the %s's picture (%s), %.0f degrees off its line of sight."),
                                  View.bPlay ? TEXT("player camera") : TEXT("viewport"), Edge, Angle),
                  View.bPlay ? nullptr : ActorCall(TEXT("control_editor"), TEXT("focus_actor"), Actor));
    }
    else
    {
        Tree.Pass(TEXT("inView"), TEXT("Some of it is inside the camera's picture."));
        CheckSightLines(Tree, Actor, Bounds, View);
    }
    for (const UPrimitiveComponent* Part : Parts)
    {
        if (View.bPlay && Part->bOnlyOwnerSee && Actor != View.ViewTarget && Actor->GetOwner() != View.ViewTarget)
        {
            Tree.Fail(TEXT("ownerSee"), TEXT("ONLY_OWNER_SEES"), FString::Printf(TEXT("%s draws only for its owner (Only Owner See)."), *Part->GetName()));
            return;
        }
        if (View.bPlay && Part->bOwnerNoSee && (Actor == View.ViewTarget || Actor->GetOwner() == View.ViewTarget))
        {
            Tree.Fail(TEXT("ownerSee"), TEXT("OWNER_NO_SEE"), FString::Printf(TEXT("%s is hidden from its owner, the player looking (Owner No See)."), *Part->GetName()));
            return;
        }
    }
}
} // namespace

bool ExplainVisible(UEngineWireSubsystem& Self, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    AActor* Actor = Name.IsEmpty() ? nullptr : McpHandlerUtils::FindActorByName(Name);
    if (!Actor)
    {
        Self.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No actor named '%s' in the level."), *Name), TEXT("ACTOR_NOT_FOUND"));
        return true;
    }
    const FView View = CurrentView(Actor->GetWorld());
    FTree Tree;
    if (Actor->IsHidden())
    {
        TSharedPtr<FJsonObject> Fix = ActorCall(TEXT("control_actor"), TEXT("set_visibility"), Actor);
        Fix->GetObjectField(TEXT("params"))->SetBoolField(TEXT("visible"), true);
        Tree.Fail(TEXT("hidden"), TEXT("HIDDEN_IN_GAME"), TEXT("It is hidden in the game (Actor Hidden In Game): Play does not draw it."), Fix);
    }
    else if (!View.bPlay && Actor->IsHiddenEd())
    {
        Tree.Fail(TEXT("hidden"), TEXT("HIDDEN_IN_EDITOR"), TEXT("It is hidden in the editor (the outliner's eye, or a hidden layer)."));
    }
    else
    {
        Tree.Pass(TEXT("hidden"), TEXT("It is not hidden."));
    }
    if (View.bPlay && Actor->IsEditorOnly())
    {
        Tree.Fail(TEXT("editorOnly"), TEXT("EDITOR_ONLY"), TEXT("It is editor-only, so the game does not have it."));
    }
    if (const ULevel* Level = Actor->GetLevel(); Level && !Level->bIsVisible)
    {
        Tree.Fail(TEXT("level"), TEXT("LEVEL_HIDDEN"), FString::Printf(TEXT("Its level '%s' is loaded but not visible."), *Level->GetOuter()->GetName()));
    }
    const TArray<UPrimitiveComponent*> Parts = Drawn(Actor, View.bPlay);
    if (Parts.Num() == 0)
    {
        Tree.Fail(TEXT("components"), TEXT("NOTHING_TO_DRAW"),
                  TEXT("None of its components draws: each is hidden, unregistered, or empty: a mesh component with no mesh set (a Character's own Mesh starts so), or a particle system with no live particles."));
    }
    else
    {
        Tree.Pass(TEXT("components"), FString::Printf(TEXT("%d component(s) draw, first %s."), Parts.Num(), *Parts[0]->GetName()));
        CheckView(Tree, Actor, Parts, View);
    }
    const TSharedPtr<FJsonObject> Placement = MakeShared<FJsonObject>();
    McpPlacement::DescribePlacement(Actor, Placement);
    const TSharedPtr<FJsonObject>* Suggested = nullptr;
    if (Placement->TryGetObjectField(TEXT("suggestedLocation"), Suggested) && Suggested)
    {
        TSharedPtr<FJsonObject> Fix = ActorCall(TEXT("control_actor"), TEXT("set_transform"), Actor);
        Fix->GetObjectField(TEXT("params"))->SetObjectField(TEXT("location"), *Suggested);
        Tree.Fail(TEXT("placement"), TEXT("BURIED"), Placement->GetStringField(TEXT("placementWarning")), Fix);
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Tree.WriteTo(Result);
    Result->SetStringField(TEXT("viewFrom"), View.bPlay ? TEXT("player camera") : TEXT("editor viewport"));
    Self.SendAutomationResponse(Socket, RequestId, true, Tree.Summary(FString::Printf(TEXT("Why '%s' is not seen"), *McpActorRef(Actor))), Result);
    return true;
}
} // namespace McpExplain
