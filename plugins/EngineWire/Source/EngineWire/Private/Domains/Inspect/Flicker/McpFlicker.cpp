// McpFlicker.cpp: inspect find_flicker (McpFlicker.h): draws the moment, measures it, and names what stands where it flickers.
#include "Domains/Inspect/Flicker/McpFlicker.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Engine/StaticMesh.h"
#include "Foundation/McpCapabilityAuthorization.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Materials/MaterialInterface.h"
#include "SceneView.h"

namespace McpFlicker
{
namespace HandleParts
{
constexpr int32 Settle = 8;        // drawings after which the smoothing has let go of what moved before
constexpr int32 MostDrawings = 40; // it shifts its samples over 8 drawings, over 32 at half the resolution
constexpr int32 Enough = 16;
constexpr double DrawFor = 6.0, NameFor = 3.0; // seconds the editor is held at most, on a machine that draws slowly

struct FPicture
{
    UWorld* World = nullptr;
    FViewport* Viewport = nullptr;
    UGameViewportClient* Game = nullptr;     // the running game's, or
    FEditorViewportClient* Editor = nullptr; // the level viewport's
};

// The view as it is drawn in play, for as long as this lives: a level viewport that is not realtime is smoothed another way,
// and in a paused game the smoothing stands still with everything else, so nothing would seem to flicker.
struct FAsPlayed
{
    explicit FAsPlayed(const FPicture& In) : Of(In), bMoveable(In.World->bIsCameraMoveableWhenPaused), bEditorView(In.Editor && !In.Editor->IsInGameView())
    {
        Of.World->bIsCameraMoveableWhenPaused = true;
        if (bEditorView)
        {
            Of.Editor->SetGameView(true);
        }
        if (Of.Editor)
        {
            Of.Editor->AddRealtimeOverride(true, Why());
        }
    }
    ~FAsPlayed()
    {
        Of.World->bIsCameraMoveableWhenPaused = bMoveable;
        if (Of.Editor)
        {
            Of.Editor->RemoveRealtimeOverride(Why(), false);
        }
        if (bEditorView)
        {
            Of.Editor->SetGameView(false);
        }
        if (Of.Editor)
        {
            Of.Editor->Invalidate();
        }
    }
    static FText Why() { return NSLOCTEXT("EngineWire", "McpFlicker", "EngineWire looks for flicker"); }
    FPicture Of;
    bool bMoveable, bEditorView;
};

bool Take(const TSharedPtr<FJsonObject>& Payload, FPicture& Out, FString& OutError, FString& OutCode)
{
    if (!McpHandlerUtils::IsPlaySessionRunning() || GEditor->bIsSimulatingInEditor)
    {
        McpInspectHandlers::FMcpViewCapture View;
        if (!McpInspectHandlers::McpCaptureView(Payload, TEXT("find_flicker"), true, View, OutError, OutCode))
        {
            return false;
        }
        Out = {View.Client->GetWorld(), View.Client->Viewport, nullptr, View.Client};
        return true;
    }
    for (const TCHAR* Field : {TEXT("location"), TEXT("rotation"), TEXT("fov"), TEXT("camera")})
    {
        if (Payload->HasField(Field))
        {
            OutError = FString::Printf(TEXT("While the game runs, its own picture is looked at, as the player sees it: %s places the level viewport's camera, which is looked through when no game runs."), Field);
            OutCode = TEXT("INVALID_ARGUMENT");
            return false;
        }
    }
    Out.World = McpHandlerUtils::GetPlayWorld();
    Out.Game = Out.World ? Out.World->GetGameViewport() : nullptr;
    Out.Viewport = Out.Game ? Out.Game->Viewport : nullptr;
    const bool bDrawn = FApp::CanEverRender() && Out.Viewport && Out.Viewport->GetSizeXY().GetMin() > 0 && Out.World->GetFirstLocalPlayerFromController();
    OutError = !Out.World ? McpHandlerUtils::WithheldEditorMessage : FApp::CanEverRender()
        ? TEXT("The game has no picture yet: its window has no size, or no player looks into it.") : TEXT("This editor does not render (it was started with -nullrhi).");
    OutCode = !Out.World ? McpAuthorizationCodes::PathNotPermitted : FApp::CanEverRender() ? TEXT("VIEWPORT_NOT_READY") : TEXT("NO_RENDERER");
    return bDrawn;
}

// What stands at Spot, the sight of it from its points; what lies in one plane there goes to OutReasons, each pair once.
TArray<TSharedPtr<FJsonValue>> Standing(const FSpot& Spot, const FSceneView& View, UWorld& World, double Until, TArray<FString>& OutReasons)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    TSet<const UPrimitiveComponent*> Known;
    const auto Name = [](const FSurface& Each) { return Each.Part->GetOwner() ? McpActorRef(Each.Part->GetOwner()) : Each.Part->GetName(); };
    for (const FIntPoint& Point : Spot.Points)
    {
        if (Rows.Num() > 0 && FPlatformTime::Seconds() > Until)
        {
            break;
        }
        FVector From, Toward;
        View.DeprojectFVector2D(FVector2D(Point), From, Toward);
        const TArray<FSurface> Met = Along(World, From, Toward * 2000000.0);
        for (int32 At = 0; At < Met.Num(); ++At)
        {
            const FSurface& Each = Met[At];
            bool bKnown = false;
            Known.Add(Each.Part, &bKnown);
            if (!bKnown && Rows.Num() < 4)
            {
                const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("actorName"), Name(Each));
                Row->SetStringField(TEXT("componentName"), Each.Part->GetName());
                if (Each.Material)
                {
                    Row->SetStringField(TEXT("material"), Each.Material->GetPathName());
                }
                Row->SetNumberField(TEXT("distance"), FMath::RoundToDouble(Each.Distance));
                Rows.Add(MakeShared<FJsonValueObject>(Row));
            }
            if (At + 1 < Met.Num() && InOnePlane(Each, Met[At + 1]))
            {
                const FSurface& Other = Met[At + 1];
                const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Each.Part);
                OutReasons.AddUnique(Each.Part == Other.Part && !Each.Part->IsA<UInstancedStaticMeshComponent>()
                    ? FString::Printf(TEXT("%s has two faces of its own in one plane (%s): part them in the model."), *Name(Each), Mesh && Mesh->GetStaticMesh() ? *Mesh->GetStaticMesh()->GetPathName() : *Each.Part->GetName())
                    : FString::Printf(TEXT("%s of %s and %s of %s lie in one plane, so either is in front by turns: control_actor fix_coplanar with nameFilter \"%s\" parts them, with no game running."),
                                      *Each.Part->GetName(), *Name(Each), *Other.Part->GetName(), *Name(Other), *Name(Each)));
            }
            if (!Each.Material || Each.Material->GetBlendMode() == BLEND_Opaque)
            {
                break; // nothing behind it is seen
            }
        }
    }
    return Rows;
}
} // namespace HandleParts

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace HandleParts;
    FPicture Picture;
    FString Error, Code;
    if (!Take(Payload, Picture, Error, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, Code);
        return true;
    }
    FMap Map;
    TArray<FColor> Pixels;
    const FIntPoint Size = Picture.Viewport->GetSizeXY();
    const double Began = FPlatformTime::Seconds();
    {
        const FAsPlayed AsPlayed(Picture);
        DrawViewportFramesForMcp(Picture.Viewport, Picture.World, Settle);
        for (int32 At = 0; At < MostDrawings && (At < Enough || FPlatformTime::Seconds() - Began < DrawFor); ++At)
        {
            DrawViewportFramesForMcp(Picture.Viewport, Picture.World, 1);
            if (!Picture.Viewport->ReadPixels(Pixels, FReadSurfaceDataFlags(RCM_UNorm)) || Pixels.Num() < Size.X * Size.Y)
            {
                Bridge.SendAutomationError(Socket, RequestId, TEXT("The picture could not be read back."), TEXT("CAPTURE_FAILED"));
                return true;
            }
            Map.See(Pixels, Size);
        }
    }
    const FEngineShowFlags& Flags = Picture.Game ? Picture.Game->EngineShowFlags : Picture.Editor->EngineShowFlags;
    FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Picture.Viewport, Picture.World->Scene, Flags).SetRealtimeUpdate(true));
    FVector Eye;
    FRotator Facing;
    const FSceneView* View = Picture.Game ? Picture.World->GetFirstLocalPlayerFromController()->CalcSceneView(&Family, Eye, Facing, Picture.Viewport)
                                          : Picture.Editor->CalcSceneView(&Family);
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    TArray<FString> Planes, Whole;
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FIntRect> Boxes;
    const double Until = FPlatformTime::Seconds() + NameFor;
    for (const FSpot& Spot : Map.Spots(8))
    {
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("number"), Rows.Num() + 1);
        TArray<TSharedPtr<FJsonValue>> Box;
        for (const double Share : {double(Spot.Box.Min.X) / Size.X, double(Spot.Box.Min.Y) / Size.Y, double(Spot.Box.Max.X) / Size.X, double(Spot.Box.Max.Y) / Size.Y})
        {
            Box.Add(MakeShared<FJsonValueNumber>(McpRoundTo(100.0 * Share, 10.0)));
        }
        Row->SetArrayField(TEXT("box"), Box);
        Row->SetNumberField(TEXT("percent"), McpRoundTo(Spot.Percent, 1000.0));
        if (View)
        {
            Row->SetArrayField(TEXT("standing"), Standing(Spot, *View, *Picture.World, Until, Planes));
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        Boxes.Add(Spot.Box);
    }
    FString Smoothing;
    if (View)
    {
        Whole = Reasons(*View, Smoothing);
    }
    Result->SetNumberField(TEXT("percent"), McpRoundTo(Map.Percent(), 1000.0));
    Result->SetNumberField(TEXT("drawings"), Map.Drawings);
    Result->SetStringField(TEXT("smoothing"), Smoothing);
    Result->SetArrayField(TEXT("spots"), Rows);
    if (Rows.Num() > 0)
    {
        Planes.Append(Whole);
        Result->SetArrayField(TEXT("reasons"), McpHandlerUtils::ToJsonStringArray(Planes));
        Result->SetStringField(TEXT("imageBase64"), McpInspectHandlers::McpLabelledViewPng(Pixels, Size, Boxes));
        Result->SetStringField(TEXT("mimeType"), TEXT("image/png"));
    }
    McpWarnFrameStillBuilding(Result);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        Rows.Num() > 0 ? FString::Printf(TEXT("%.2f %% of the picture flickers, in %d place(s), numbered in the image."), Map.Percent(), Rows.Num())
        : Map.Percent() > 0.0 ? FString::Printf(TEXT("No place flickers: only single pixels do (%.3f %% of the picture), too few in any one place to be seen."), Map.Percent())
                              : FString::Printf(TEXT("Nothing flickers here: %d drawings of this moment are alike."), Map.Drawings), Result);
    return true;
}
} // namespace McpFlicker
