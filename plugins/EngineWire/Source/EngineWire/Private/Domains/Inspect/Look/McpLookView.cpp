// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): which view is captured (a camera actor, the player, a pose, the level viewport) and how a frame of
// it is drawn and read back, once the view has settled.

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCaptureScope.h"
#include "Domains/Render/McpRenderCaptureStreaming.h"

#include "AssetCompilingManager.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SceneCaptureComponent2D.h"
#include "ContentStreaming.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "Foundation/Viewport/McpPlayerPicture.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "PipelineStateCache.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "ShaderCompiler.h"
#include "TextureResource.h"

namespace McpLook
{
namespace
{
constexpr int32 MaxWidth = 2048;

// Both sides are whole multiples of 8, the step the engine sizes its scene textures in (QuantizeSceneBufferSize): the
// capture's scene textures are then exactly its frame, with no border no pass of the frame writes (McpLookCaptureScope.h).
int32 ToTextureStep(double Pixels)
{
    return FMath::Max(1, int32(FMath::RoundToDouble(Pixels / 8.0))) * 8;
}

FIntPoint SizeFor(int32 Width, double Aspect)
{
    const int32 W = ToTextureStep(FMath::Clamp(Width, 64, MaxWidth));
    return FIntPoint(W, FMath::Clamp(ToTextureStep(W / FMath::Max(Aspect, 0.1)), 16, MaxWidth));
}

double ViewportAspect()
{
    FEditorViewportClient* Client = GetActiveEditorViewportClientForMcp();
    const FIntPoint Size = Client && Client->Viewport ? Client->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
    return Size.X > 0 && Size.Y > 0 ? double(Size.X) / Size.Y : 16.0 / 9.0;
}

bool PipelinesPrecaching()
{
#if MCP_HAS_PSO_PRECACHE_COUNT
    return PipelineStateCache::NumActivePrecacheRequests() > 0;
#else
    return false;
#endif
}
} // namespace

// What a frame shows only once the editor has finished building it: a shader still compiling draws with the default
// material, a mesh or texture still compiling or streaming with its proxy or low mips, and a draw whose pipeline is
// still being precached is skipped, not drawn late. So what the scene already asked for (a mesh just spawned asks for
// its pipelines, a material the editor has not compiled for this world yet asks for its shaders) is finished before a
// frame is drawn, and drawing is repeated and its compiles finished until a frame asks for nothing new (as the engine's
// screenshot tests wait, in FinishLoadingBeforeScreenshot).
bool FinishBuilding(UWorld* World, double Deadline, bool& bOutBuildCut)
{
#if MCP_HAS_MATERIAL_SUBMIT_REMAINING_JOBS
    UMaterialInterface::SubmitRemainingJobsForWorld(World); // before it, the shader jobs a world draws are queued as it draws
#endif
    const bool bShaders = GShaderCompilingManager && GShaderCompilingManager->IsCompiling();
    const bool bAssets = FAssetCompilingManager::Get().GetNumRemainingAssets() > 0;
    const bool bPipelines = PipelinesPrecaching();
    if (bPipelines)
    {
        // They compile on worker threads, waited for only until the capture's deadline: a precache that never ends must
        // not hold the game thread past it.
        while (PipelinesPrecaching() && FPlatformTime::Seconds() < Deadline)
        {
            FPlatformProcess::Sleep(0.05f);
        }
        bOutBuildCut |= PipelinesPrecaching();
    }
    if (bShaders)
    {
        GShaderCompilingManager->FinishAllCompilation();
    }
    FAssetCompilingManager::Get().FinishAllCompilation();
    IStreamingManager::Get().StreamAllResources(0.0f);
    return bShaders || bAssets || bPipelines;
}

TMap<FString, int32> QualityLevels()
{
    TMap<FString, int32> Out;
    IConsoleManager::Get().ForEachConsoleObjectThatStartsWith(FConsoleObjectVisitor::CreateLambda([&Out](const TCHAR* Name, IConsoleObject* Object)
    {
        const IConsoleVariable* const Variable = Object->AsVariable();
        // Beside each level stand its count (sg.ShadowQuality.NumLevels) and what tests override.
        if (Variable && FString(Name).EndsWith(TEXT("Quality")) && !FString(Name).Equals(TEXT("sg.ResolutionQuality"), ESearchCase::IgnoreCase))
        {
            Out.Add(Name, Variable->GetInt());
        }
    }), TEXT("sg."));
    return Out;
}

bool CameraView(UWorld* World, const FString& Name, int32 Width, double Aspect, FView& Out, FString& OutCode, FString& OutError)
{
    FMinimalViewInfo Info;
    const APlayerController* Player = nullptr;
    if (Name.Equals(TEXT("player"), ESearchCase::IgnoreCase))
    {
        Player = World ? World->GetFirstPlayerController() : nullptr;
        if (Player && Player->PlayerCameraManager)
        {
#if MCP_HAS_CAMERA_CACHE_VIEW
            Info = Player->PlayerCameraManager->GetCameraCacheView();
#else
            Info = Player->PlayerCameraManager->GetCameraCachePOV();
#endif
        }
        else
        {
            OutCode = TEXT("PIE_NOT_RUNNING");
            OutError = TEXT("'player' is the running game's camera: start Play first, or name a camera actor.");
            return false;
        }
    }
    else
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Name, true);
        UCameraComponent* Camera = Actor ? Actor->FindComponentByClass<UCameraComponent>() : nullptr;
        if (!Actor)
        {
            OutCode = TEXT("ACTOR_NOT_FOUND");
            OutError = FString::Printf(TEXT("no actor '%s' in the level"), *Name);
            return false;
        }
        if (!Camera)
        {
            OutCode = TEXT("INVALID_ARGUMENT");
            OutError = FString::Printf(TEXT("'%s' has no camera component to look through"), *Name);
            return false;
        }
        // The view the camera would hand a player now: a cine camera's field of view from its lens and filmback.
        Camera->GetCameraView(0.f, Info);
    }
    if (Info.ProjectionMode != ECameraProjectionMode::Perspective)
    {
        OutCode = TEXT("INVALID_ARGUMENT");
        OutError = FString::Printf(TEXT("'%s' is not a perspective camera"), *Name);
        return false;
    }
    Out.Location = Info.Location;
    Out.Rotation = Info.Rotation;
    Out.Camera = Name;
    Out.Size = SizeFor(Width, Info.bConstrainAspectRatio && Info.AspectRatio > 0.f ? Info.AspectRatio : Aspect);
    Out.Fov = Player ? McpPlayerAngleAcross(*Player, Out.Size) : Info.FOV;
    Out.bPostProcess = Info.PostProcessBlendWeight > 0.f;
    Out.PostProcess = Info.PostProcessSettings;
    Out.PostProcessWeight = Info.PostProcessBlendWeight;
    return true;
}

bool ReadView(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FView& Out, FString& OutCode, FString& OutError)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    if (!ParseSource(GetJsonStringField(Payload, TEXT("source")), Out.Source))
    {
        OutError = TEXT("source is ldr (what the player sees, after tone mapping and post) or hdr (the scene's light before the tone mapper)");
        return false;
    }
    const int32 Width = GetJsonIntField(Payload, TEXT("width"), 512);
    if (Width < 64 || Width > MaxWidth)
    {
        OutError = FString::Printf(TEXT("width is 64-%d pixels"), MaxWidth);
        return false;
    }
    const FString Camera = GetJsonStringField(Payload, TEXT("camera"));
    if (!Camera.IsEmpty())
    {
        if (Payload->HasField(TEXT("location")) || Payload->HasField(TEXT("rotation")) || Payload->HasField(TEXT("fov")))
        {
            OutError = TEXT("camera gives the view its place, turn and field of view: leave location, rotation and fov out");
            return false;
        }
        const ESource Source = Out.Source;
        if (!CameraView(World, Camera, Width, ViewportAspect(), Out, OutCode, OutError))
        {
            return false;
        }
        Out.Source = Source;
        return true;
    }
    FEditorViewportClient* Client = GetActiveEditorViewportClientForMcp();
    const FVector DefaultLocation = Client ? Client->GetViewLocation() : FVector::ZeroVector;
    const FRotator DefaultRotation = Client ? Client->GetViewRotation() : FRotator::ZeroRotator;
    const float DefaultFov = Client ? Client->ViewFOV : 90.f;
    if (!Client && !(Payload->HasField(TEXT("location")) && Payload->HasField(TEXT("rotation"))))
    {
        OutCode = TEXT("VIEWPORT_NOT_AVAILABLE");
        OutError = TEXT("no level viewport is open to take the view from: give camera, or location and rotation");
        return false;
    }
    Out.Location = ExtractVectorField(Payload, TEXT("location"), DefaultLocation);
    Out.Rotation = ExtractRotatorField(Payload, TEXT("rotation"), DefaultRotation);
    Out.Fov = float(FMath::Clamp(GetJsonNumberField(Payload, TEXT("fov"), DefaultFov), 5.0, 170.0));
    Out.Size = SizeFor(Width, ViewportAspect());
    return true;
}

TArray<FLinearColor> Capture(UWorld* World, const FView& View, int32 WarmupFrames, double Deadline, bool& bOutBuildCut)
{
    // An editor that never renders (-nullrhi) has no texture behind the target, and reading it back faults.
    if (!World || !FApp::CanEverRender())
    {
        return {};
    }
    const FHeldWorldTime HeldTime(*World);
    const FCaptureConsoleVariables CaptureVariables;
    UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
    Target->ClearColor = FLinearColor::Black;
    // 32-bit float through the render target format (InitCustomFormat takes PF_A32B32G32R32F only from 5.2), linear so
    // the values are kept as written, and the final colour written as the screen gets it (sRGB of the light).
    Target->RenderTargetFormat = RTF_RGBA32f;
    Target->bForceLinearGamma = true;
    Target->InitAutoFormat(View.Size.X, View.Size.Y);
    EncodeAsDisplayForMcp(*Target);
    Target->UpdateResourceImmediate(true);
    USceneCaptureComponent2D* Camera = NewObject<USceneCaptureComponent2D>(GetTransientPackage());
    Camera->bCaptureEveryFrame = false;
    Camera->bCaptureOnMovement = false;
    // Without a view state of its own a capture has no eye adaptation (it draws at an exposure of 1) and no history for
    // temporal anti-aliasing or volumetric fog; kept, the frames before the one read build that history.
    Camera->bAlwaysPersistRenderingState = true;
    Camera->CaptureSource = View.Source == ESource::Hdr ? SCS_SceneColorHDR : SCS_FinalColorLDR;
    Camera->FOVAngle = View.Fov;
    if (View.bPostProcess)
    {
        Camera->PostProcessSettings = View.PostProcess;
        Camera->PostProcessBlendWeight = View.PostProcessWeight;
    }
    Camera->TextureTarget = Target;
    Camera->SetWorldLocationAndRotation(View.Location, View.Rotation);
    Camera->RegisterComponentWithWorld(World);
    // Each draw is a frame of the scene of its own (FScene's frame number advances, as for a frame the engine draws): the
    // scene texture size the capture asks for (McpLookCaptureScope.h) holds only once the engine's history of recent
    // frames' sizes holds no frame of another view.
    const auto DrawFrame = [World, Camera]()
    {
        if (World->Scene)
        {
            World->Scene->IncrementFrameNumber();
        }
        Camera->CaptureScene();
    };
    FlushRenderingCommands();
    FinishBuilding(World, Deadline, bOutBuildCut);
    // The streamer is told about this view too, as capture_scene does: a subject no editor view is near is drawn at the
    // mips this view needs, not the few still resident (a wait of 0 would have no limit, so at least 0.1 s).
    McpRenderHandlers::StreamForCapture(Camera, nullptr, FMath::Clamp(float(Deadline - FPlatformTime::Seconds()), 0.1f, 10.0f));
    if (!FrameSkyCaptured())
    {
        // Calls and runners draw a look in a frame that captured its sky (McpLookFrameSky.cpp); anything else captures
        // the sky itself, which holds when no viewport has drawn yet in this engine frame.
        CaptureSkyLight(World, View);
    }
    for (int32 Pass = 0; Pass < 16; ++Pass)
    {
        DrawFrame();
        FlushRenderingCommands();
        if (!FinishBuilding(World, Deadline, bOutBuildCut) && Pass + 1 >= SceneTextureHistoryFrames)
        {
            break;
        }
    }
    for (int32 Frame = 0; Frame <= FMath::Clamp(WarmupFrames, 0, 64); ++Frame)
    {
        // A camera cut snaps eye adaptation to its target (and restarts temporal history, which the frames after it
        // rebuild at the held step), so the exposure does not depend on how many frames came before.
        Camera->bCameraCutThisFrame = Frame == 0;
        DrawFrame();
    }
    TArray<FLinearColor> Pixels;
    Target->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels);
    Camera->DestroyComponent();
    Target->ReleaseResource();
    return Pixels.Num() == View.Size.X * View.Size.Y ? Pixels : TArray<FLinearColor>();
}

} // namespace McpLook
