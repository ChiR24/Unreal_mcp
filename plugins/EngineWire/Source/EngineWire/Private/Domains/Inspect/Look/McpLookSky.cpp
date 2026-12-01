// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): the real-time sky light a look is lit by, captured from the scene as it stands at the held instant.
//
// A sky light with real-time capture is the sky as the renderer last captured it (FScene::AllocateAndCaptureFrameSkyEnvMap):
// the engine captures it only while drawing a view family of its own (a game or editor viewport), never a scene capture,
// at most once an engine frame, and a few cube faces a frame at a time (r.SkyLight.RealTimeReflectionCapture.TimeSlice).
// A look is drawn by scene captures within one call, so it was lit by whatever the editor's viewport had captured so far,
// at the editor's running clock: an editor that had just started had captured almost nothing, and meshes lit by the sky
// came out black for the first half minute; later looks of an unchanged scene drifted with the clouds the viewport saw.
// So a look draws one frame of its own as a game would, at the held instant and with the whole sky captured in that
// frame (McpLookCaptureScope.h), in the engine frame its frames are drawn in, once the worlds have ticked
// (McpLookFrameSky.cpp), and its frames are lit by the sky as it is at that instant.
#include "Domains/Inspect/Look/McpLook.h"

#include "CanvasTypes.h"
#include "Components/SkyLightComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineModule.h"
#include "Engine/Engine.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "LegacyScreenPercentageDriver.h"
#include "RendererInterface.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpLook
{
namespace
{
bool HasRealTimeSkyLight(UWorld* World)
{
    for (TObjectIterator<USkyLightComponent> It; It; ++It)
    {
        if (It->GetWorld() == World && It->IsRegistered() && It->IsVisible() && It->IsRealTimeCaptureEnabled())
        {
            return true;
        }
    }
    return false;
}
} // namespace

bool CaptureSkyLight(UWorld* World, const FView& View)
{
    if (!World || !World->Scene || !HasRealTimeSkyLight(World))
    {
        return false;
    }
    // The frame's size is the look's own: the scene textures are then sized as for the look's frames that follow.
    UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    Target->RenderTargetFormat = RTF_RGBA16f;
    Target->InitAutoFormat(View.Size.X, View.Size.Y);
    Target->UpdateResourceImmediate(true);
    FTextureRenderTargetResource* Resource = Target->GameThread_GetRenderTargetResource();

    FCanvas Canvas(Resource, nullptr, World, MCP_WORLD_FEATURE_LEVEL(World));
    FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Resource, World->Scene, FEngineShowFlags(ESFIM_Game))
                                       .SetTime(World->GetTime())
                                       .SetRealtimeUpdate(true));
    Family.EngineShowFlags.ScreenPercentage = false;
    Family.SetScreenPercentageInterface(new FLegacyScreenPercentageDriver(Family, 1.0f));

    FSceneViewInitOptions Init;
    Init.SetViewRectangle(FIntRect(FIntPoint::ZeroValue, View.Size));
    Init.ViewFamily = &Family;
    Init.ViewOrigin = View.Location;
    // Unreal's view space looks down +Z with +X right and +Y up; the camera looks down its +X.
    Init.ViewRotationMatrix = FInverseRotationMatrix(View.Rotation) *
        FMatrix(FPlane(0, 0, 1, 0), FPlane(1, 0, 0, 0), FPlane(0, 1, 0, 0), FPlane(0, 0, 0, 1));
    const float HalfFov = FMath::DegreesToRadians(View.Fov) * 0.5f;
    Init.ProjectionMatrix = FReversedZPerspectiveMatrix(HalfFov, HalfFov, 1.0f, float(View.Size.X) / View.Size.Y, GNearClippingPlane,
                                                        GNearClippingPlane);
    FSceneView* SceneView = new FSceneView(Init);
    Family.Views.Add(SceneView);
    SceneView->StartFinalPostprocessSettings(View.Location);
    if (View.bPostProcess)
    {
        SceneView->OverridePostProcessSettings(View.PostProcess, View.PostProcessWeight);
    }
    SceneView->EndFinalPostprocessSettings(Init);

    // As a game viewport draws its frame (UGameViewportClient::Draw): the view extensions see it before it is rendered.
    Family.ViewExtensions = GEngine->ViewExtensions->GatherActiveExtensions(FSceneViewExtensionContext(World->Scene));
    for (const FSceneViewExtensionRef& Extension : Family.ViewExtensions)
    {
        Extension->SetupViewFamily(Family);
        Extension->SetupView(Family, *SceneView);
    }
    GetRendererModule().BeginRenderingViewFamily(&Canvas, &Family);
    Target->ReleaseResource();
    return true;
}
} // namespace McpLook
