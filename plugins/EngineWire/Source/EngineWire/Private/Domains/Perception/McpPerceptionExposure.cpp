// Copyright (c) 2025 EngineWire Contributors
//
// describe_view's frames for saveAs and compareWith drawn at one exposure (FViewExposureHold, McpPerception.h).

#include "Domains/Perception/McpPerception.h"

#include "EditorViewportClient.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "HAL/IConsoleManager.h"
#include "SceneManagement.h"

namespace McpPerception
{
namespace
{
constexpr int32 MaxSettleFrames = 16; // frames drawn at most for the held exposure to reach the frame read
bool GHeldKnown = false;
float GHeldExposure = 0.f;
constexpr int32 ReadbackFrames = 3; // frames for a new setting to be read back before it is corrected

// The luminance a fixed exposure of EV100 0 maps to white, as the renderer reckons it (PostProcessEyeAdaptation.cpp:
// 0.78, the ISO 12232 saturation constant, over the lens attenuation when the extended luminance range is on, else 1).
float LuminanceMax()
{
    const IConsoleVariable* Extended = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
    const IConsoleVariable* Lens = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.LensAttenuation"));
    return Extended && Extended->GetInt() != 0 ? 0.78f / FMath::Max(Lens ? Lens->GetFloat() : 0.78f, 0.01f) : 1.f;
}

// The EV100 that a fixed exposure draws the view at to scale the scene by Exposure, as the adapted view does: a fixed
// exposure maps luminance LuminanceMax * 2^EV100 to white, with no compensation, so its scale is the inverse of that.
float Ev100ForExposure(float Exposure)
{
    return FMath::Log2(1.f / (Exposure * LuminanceMax()));
}

// The exposure the view's eye adaptation last settled on, read back from the renderer; 0 where the engine reads none
// back (the frames are then drawn as the view draws them, as before anything has adapted).
float LastExposure(const FSceneViewStateInterface* State)
{
#if MCP_HAS_VIEW_STATE_EYE_ADAPTATION_EXPOSURE
    return State ? State->GetLastEyeAdaptationExposure() : 0.f;
#else
    (void)State;
    return 0.f;
#endif
}
} // namespace

FViewExposureHold::FViewExposureHold(const TSharedPtr<FJsonObject>& Payload)
{
    Client = GetActiveEditorViewportClientForMcp();
    if (!Client || !Client->Viewport)
    {
        return;
    }
    if (Client->ExposureSettings.bFixed)
    {
        GHeldKnown = true; // the person's own fixed exposure: every frame is drawn at it already
        GHeldExposure = 1.f / (LuminanceMax() * FMath::Pow(2.f, Client->ExposureSettings.FixedEV100));
        return;
    }
    // The exposure to draw at: the saved frame's for a comparison, else the one the view has adapted to.
    float Exposure = 0.f;
    const FString CompareWith = GetJsonStringField(Payload, TEXT("compareWith"));
    if (CompareWith.IsEmpty() || !SavedViewExposure(CompareWith, Exposure))
    {
        Exposure = LastExposure(Client->ViewState.GetReference());
    }
    if (!(Exposure > 0.f) || !FMath::IsFinite(Exposure) || !MCP_HAS_VIEW_STATE_EYE_ADAPTATION_EXPOSURE)
    {
        return; // nothing adapted yet: the frames are drawn as the view draws them
    }
    PreviousEv100 = Client->ExposureSettings.FixedEV100;
    bPreviousFixed = Client->ExposureSettings.bFixed;
    // Metered by nothing: manual metering reads no histogram, so nothing in the frame (its average, its local exposure)
    // adapts from one frame to the next, and the fixed exposure sets the level.
    Metering = IConsoleManager::Get().FindConsoleVariable(TEXT("r.EyeAdaptation.MethodOverride"));
    PreviousMetering = Metering ? Metering->GetInt() : -1;
    if (Metering)
    {
        Metering->Set(3, ECVF_SetByCode);
    }
    Client->ExposureSettings.bFixed = true;
    bHeld = true;
    // The fixed exposure that gives that scale, found as the renderer reads it back: a frame is tone mapped with the
    // exposure an earlier frame worked out, read back some frames later, so frames are drawn (the setting corrected by
    // what was read) until it reads back the exposure asked for, and one more, so the frame read is drawn at it.
    float Ev100 = Ev100ForExposure(Exposure);
    for (int32 Frame = 0; Frame < MaxSettleFrames; ++Frame)
    {
        Client->ExposureSettings.FixedEV100 = Ev100;
        Client->Invalidate();
        DrawViewportFramesForMcp(Client->Viewport, Client->GetWorld(), 1);
        const float Read = LastExposure(Client->ViewState.GetReference());
        Asked = Exposure;
        ReadBack = Read;
        Frames = Frame + 1;
        if (FMath::IsNearlyEqual(Read, Exposure, Exposure * 0.002f))
        {
            Client->Invalidate();
            DrawViewportFramesForMcp(Client->Viewport, Client->GetWorld(), 1);
            GHeldKnown = true;
            GHeldExposure = Exposure;
            break;
        }
        if (Read > 0.f && FMath::IsFinite(Read) && Frame % ReadbackFrames == ReadbackFrames - 1)
        {
            Ev100 += FMath::Log2(Read / Exposure); // a larger EV100 draws darker
        }
    }
}

FViewExposureHold::~FViewExposureHold()
{
    if (bHeld && Client)
    {
        Client->ExposureSettings.FixedEV100 = PreviousEv100;
        Client->ExposureSettings.bFixed = bPreviousFixed;
        if (Metering)
        {
            Metering->Set(PreviousMetering, ECVF_SetByCode);
        }
        Client->Invalidate();
    }
    GHeldKnown = false;
}

TSharedPtr<FJsonObject> FViewExposureHold::Describe() const
{
    if (!bHeld)
    {
        return nullptr;
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("exposure"), Asked);
    Out->SetNumberField(TEXT("readBack"), ReadBack);
    Out->SetBoolField(TEXT("held"), FMath::IsNearlyEqual(ReadBack, Asked, Asked * 0.002f));
    Out->SetNumberField(TEXT("frames"), Frames);
    return Out;
}

bool FViewExposureHold::Current(float& OutExposure)
{
    OutExposure = GHeldExposure;
    return GHeldKnown;
}
} // namespace McpPerception
