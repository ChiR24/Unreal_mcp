// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): the sky light a look is lit by, captured in the engine frame the look is drawn in, after the worlds
// have ticked and before the editor draws its viewports.
//
// The engine captures a real-time sky light once an engine frame, in the first view family drawn as a game or editor
// viewport draws (FScene::AllocateAndCaptureFrameSkyEnvMap; McpLookSky.cpp). Calls and runners (scripts, Play tests,
// playtest legs, explore) go on late in the engine's frame (the core ticker), after the editor has drawn its viewports:
// a viewport that drew in that frame had already captured the sky, a few cube faces at the editor's running clock, and a
// look's own capture of the sky was skipped. So what draws a look waits for an engine frame that captured the whole sky
// for it (RequestFrameSky, then FrameSkyCaptured): a call is answered a frame later (UEngineWireSubsystem::
// WaitForLookFrame), a runner judges it a frame later or asks a frame ahead (LookFrameReady). That frame captures it at
// the held instant once the worlds have ticked (the editor's tickable game objects, ticked after the editor and Play
// worlds and before any viewport draws), so a look in the running game is lit by the sky of the game as it stands when
// the look is judged, whichever viewports draw in that frame.
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCaptureScope.h"

#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "RenderingThread.h"
#include "Tickable.h"
#include "TickableEditorObject.h"

namespace McpLook
{
namespace
{
uint64 GSkyFrame = MAX_uint64;
uint64 GWantedFrame = 0; // the engine frame the sky was last asked for in
bool GWanted = false;
int32 GAttempts = 0;
double GDeadline = 0.0; // the real time the sky asked for waits on precaching pipelines until, over all its attempts
// Frames a sky is captured again while the editor still builds what it asks for, before it is taken as it is (an editor
// that never stops compiling must not hold the calls waiting for it); past GDeadline it is taken as it is at once.
constexpr int32 MaxAttempts = 8;

void CaptureNow()
{
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    if (World && FApp::CanEverRender())
    {
        const FHeldWorldTime HeldTime(*World);
        const FCaptureConsoleVariables CaptureVariables;
        bool bBuildCut = false;
        FinishBuilding(World, GDeadline, bBuildCut);
        // The sky is captured from the sky light's own place whatever the view (its CapturePosition), and a view with
        // no state of its own draws at a fixed exposure: any small view captures the same sky.
        FView View;
        View.Size = FIntPoint(64, 64);
        CaptureSkyLight(World, View);
        FlushRenderingCommands();
        // A sky drawn while what it asked for (the sky's materials as a sky capture draws them) was still being built is
        // not the sky: it is captured again in the next frame, until a capture asks for nothing new.
        if (FinishBuilding(World, GDeadline, bBuildCut) && !bBuildCut && ++GAttempts < MaxAttempts)
        {
            GWantedFrame = GFrameCounter;
            return;
        }
    }
    GWanted = false;
    GAttempts = 0;
    GSkyFrame = GFrameCounter;
}

// After the editor and Play worlds have ticked, before any viewport draws (UEditorEngine::Tick ticks the tickable game
// objects of no world there, in every frame a world ticked).
class FAfterWorlds final : public FTickableGameObject
{
public:
    virtual void Tick(float) override
    {
        if (GWanted)
        {
            CaptureNow();
        }
    }
    virtual bool IsTickableInEditor() const override { return true; }
    virtual bool IsTickableWhenPaused() const override { return true; }
    virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Always; }
    virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FMcpLookFrameSkyAfterWorlds, STATGROUP_Tickables); }
};

// At the start of a frame, before the viewports draw: the sky asked for before the last frame and still not captured,
// as no world ticked in that frame (the editor throttled, or Play between its fixed steps).
class FFrameStart final : public FTickableEditorObject
{
public:
    virtual void Tick(float) override
    {
        if (GWanted && GFrameCounter > GWantedFrame + 1)
        {
            CaptureNow();
        }
    }
    virtual ETickableTickType GetTickableTickType() const override { return ETickableTickType::Always; }
    virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(FMcpLookFrameSkyFrameStart, STATGROUP_Tickables); }
};

FAfterWorlds* GAfterWorlds = nullptr;
FFrameStart* GFrameStart = nullptr;
} // namespace

void RequestFrameSky(bool bAsk)
{
    if (!bAsk)
    {
        return;
    }
    if (!GAfterWorlds)
    {
        GAfterWorlds = new FAfterWorlds();
        GFrameStart = new FFrameStart();
        FCoreDelegates::OnPreExit.AddLambda([]() {
            delete GAfterWorlds;
            delete GFrameStart;
            GAfterWorlds = nullptr;
            GFrameStart = nullptr;
        });
    }
    if (!GWanted)
    {
        GWantedFrame = GFrameCounter;
        GDeadline = FPlatformTime::Seconds() + BuildWaitSeconds;
    }
    GWanted = true;
}

bool FrameSkyCaptured()
{
    return GSkyFrame == GFrameCounter;
}

bool LookFrameReady()
{
    if (!FApp::CanEverRender() || FrameSkyCaptured())
    {
        return true;
    }
    RequestFrameSky();
    return false;
}

bool DrawsLook(const FString& Tool, const TSharedPtr<FJsonObject>& Payload)
{
    const auto IsLook = [](const FString& Action)
    {
        return Action.Equals(TEXT("capture_look"), ESearchCase::IgnoreCase) || Action.Equals(TEXT("diff_look"), ESearchCase::IgnoreCase) ||
               Action.Equals(TEXT("compile_store_shots"), ESearchCase::IgnoreCase) || Action.Equals(TEXT("capture_views"), ESearchCase::IgnoreCase);
    };
    // Anything the call is given that names a look: a looksLike its runner judges (a playtest's checks, explore's
    // track, a script's expectations) or a look a script's step draws. Named but not drawn costs the call one frame.
    TFunction<bool(const TSharedPtr<FJsonValue>&)> Names = [&Names](const TSharedPtr<FJsonValue>& Value) -> bool
    {
        if (!Value.IsValid())
        {
            return false;
        }
        if (Value->Type == EJson::String)
        {
            const FString& Text = Value->AsString();
            return Text.Contains(TEXT("looksLike")) || Text.Contains(TEXT("capture_look")) || Text.Contains(TEXT("diff_look")) || Text.Contains(TEXT("capture_views"));
        }
        if (Value->Type == EJson::Array)
        {
            return Value->AsArray().ContainsByPredicate(Names);
        }
        if (Value->Type == EJson::Object && Value->AsObject().IsValid())
        {
            for (const auto& Field : Value->AsObject()->Values)
            {
                if (Names(Field.Value))
                {
                    return true;
                }
            }
        }
        return false;
    };
    // The audits asked to judge the level's kept looks (their looks check).
    const bool bAudit = Tool.Equals(TEXT("audit_rendering"), ESearchCase::IgnoreCase) || Tool.Equals(TEXT("audit_materials"), ESearchCase::IgnoreCase);
    const bool bAuditLooks = bAudit && Payload.IsValid() && McpHandlerUtils::GetStringArrayField(Payload, TEXT("checks")).ContainsByPredicate(
        [](const FString& Check) { return Check.Equals(TEXT("looks"), ESearchCase::IgnoreCase); });
    // A lighting mood's or volumetric lighting's audit judges its kept looks unless told not to; its compile keeps one
    // when asked.
    const auto Lighting = [&Tool](const TCHAR* Verb)
    {
        return Tool.Equals(FString(Verb) + TEXT("_lighting_mood"), ESearchCase::IgnoreCase) || Tool.Equals(FString(Verb) + TEXT("_volumetric_lighting"), ESearchCase::IgnoreCase);
    };
    const bool bLightingLooks = Payload.IsValid() && ((Lighting(TEXT("audit")) && GetJsonBoolField(Payload, TEXT("looks"), true)) ||
                                                      (Lighting(TEXT("compile")) && Payload->HasField(TEXT("keepLook"))));
    return IsLook(Tool) || bAuditLooks || bLightingLooks || (Payload.IsValid() && Names(MakeShared<FJsonValueObject>(Payload)));
}
} // namespace McpLook
