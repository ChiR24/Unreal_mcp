// McpFlicker.cpp: inspect find_flicker (McpFlicker.h): draws the moment, measures it, and names what stands where it flickers.
#include "Domains/Inspect/Flicker/McpFlicker.h"

#include "Domains/Inspect/Flicker/McpFlickerView.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Domains/Inspect/McpInspectShared.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Materials/MaterialInterface.h"
#include "SceneView.h"

namespace McpFlicker
{
namespace HandleParts
{
constexpr int32 Settle = 8;        // drawings after which the smoothing has let go of what moved before
constexpr int32 MostDrawings = 40; // it shifts its samples over 8 drawings, over 32 at half the resolution
constexpr int32 Enough = 24;       // three rounds of those 8: a lamp on for half of each turns back four times in them, the least that counts
constexpr double DrawFor = 6.0, NameFor = 3.0, PlanesFor = 2.0; // seconds the editor is held at most, on a machine that draws slowly

FString NameOf(const FSurface& Each) { return Each.Part->GetOwner() ? McpActorRef(Each.Part->GetOwner()) : Each.Part->GetName(); }

// That two surfaces lie in one plane, and what parts them. Either is met first by turns: the two in one order, so a pair is told once.
FString PlaneOf(const FSurface& A, const FSurface& B)
{
    const bool bFirst = NameOf(A) <= NameOf(B);
    const FSurface &One = bFirst ? A : B, &Other = bFirst ? B : A;
    const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(One.Part);
    return One.Part == Other.Part && !One.Part->IsA<UInstancedStaticMeshComponent>()
        ? FString::Printf(TEXT("%s has two faces of its own in one plane (%s): part them in the model."), *NameOf(One), Mesh && Mesh->GetStaticMesh() ? *Mesh->GetStaticMesh()->GetPathName() : *One.Part->GetName())
        : FString::Printf(TEXT("%s of %s and %s of %s lie in one plane, so either is in front by turns: control_actor fix_coplanar with nameFilter \"%s\" parts them, with no game running."),
                          *One.Part->GetName(), *NameOf(One), *Other.Part->GetName(), *NameOf(Other), *NameOf(One));
}

// What stands at Spot, the sight of it from its points; what lies in one plane there goes to OutReasons, each pair once.
TArray<TSharedPtr<FJsonValue>> Standing(const FSpot& Spot, const FSceneView& View, UWorld& World, double Until, TArray<FString>& OutReasons)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    TSet<const UPrimitiveComponent*> Known;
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
                Row->SetStringField(TEXT("actorName"), NameOf(Each));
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
                OutReasons.AddUnique(PlaneOf(Each, Met[At + 1]));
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
        FAsPlayed AsPlayed(Picture);
        for (int32 At = 0; At < Settle + MostDrawings && (At < Settle + Enough || FPlatformTime::Seconds() - Began < DrawFor); ++At)
        {
            AsPlayed.Sway();
            DrawViewportFramesForMcp(Picture.Viewport, Picture.World, 1);
            if (At < Settle)
            {
                continue;
            }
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
    // Two faces in one plane change places as the camera moves, but in the drawings of one moment only now and then, and at some
    // drawing resolutions never. So what the picture shows is asked for them as well; of one material, nobody sees them change.
    const TArray<FVector> Shared = View ? PlanesInView(*Picture.World, *View, PlanesFor) : TArray<FVector>();
    const double LookedUntil = FPlatformTime::Seconds() + PlanesFor;
    for (const FVector& Each : Shared)
    {
        FVector2D Pixel;
        if (Planes.Num() >= 8 || FPlatformTime::Seconds() > LookedUntil)
        {
            break;
        }
        if (!View->WorldToPixel(Each, Pixel) || Pixel.GetMin() < 0.0 || Pixel.X >= Size.X || Pixel.Y >= Size.Y)
        {
            continue;
        }
        FVector From, Toward;
        View->DeprojectFVector2D(Pixel, From, Toward);
        const TArray<FSurface> Met = Along(*Picture.World, From, Toward * 2000000.0);
        if (Met.Num() > 1 && InOnePlane(Met[0], Met[1]) && Met[0].Material != Met[1].Material)
        {
            Planes.AddUnique(PlaneOf(Met[0], Met[1]));
        }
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
    const int32 InPlane = Planes.Num();
    if (Rows.Num() > 0)
    {
        Planes.Append(Whole);
    }
    if (Planes.Num() > 0)
    {
        Result->SetArrayField(TEXT("reasons"), McpHandlerUtils::ToJsonStringArray(Planes));
    }
    if (Rows.Num() > 0)
    {
        Result->SetStringField(TEXT("imageBase64"), McpInspectHandlers::McpLabelledViewPng(Pixels, Size, Boxes));
        Result->SetStringField(TEXT("mimeType"), TEXT("image/png"));
    }
    McpWarnFrameStillBuilding(Result);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    const FString Later = InPlane > 0 && Rows.Num() == 0 ? TEXT(" Two faces in one plane will, as soon as the camera moves: see reasons.") : FString();
    Bridge.SendAutomationResponse(Socket, RequestId, true,
        (Rows.Num() > 0 ? FString::Printf(TEXT("%.2f %% of the picture flickers, in %d place(s), numbered in the image."), Map.Percent(), Rows.Num())
        : Map.Percent() > 0.0 ? FString::Printf(TEXT("No place flickers: only single pixels do (%.3f %% of the picture), too few in any one place to be seen."), Map.Percent())
                              : FString::Printf(TEXT("Nothing flickers here: %d drawings of this moment are alike."), Map.Drawings)) + Later, Result);
    return true;
}
} // namespace McpFlicker
