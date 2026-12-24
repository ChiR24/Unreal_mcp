// Copyright (c) 2025 EngineWire Contributors
//
// describe_view's saveAs and compareWith: frames kept under a name until the editor closes, each with the renderer's
// own noise, measured by a second capture of the unchanged state (temporal anti-aliasing and denoisers never draw the
// same frame twice), the camera it was taken from, which a comparison is taken from again, and the exposure it was
// drawn at, which a comparison is drawn at again (FViewExposureHold).

#include "Domains/Perception/McpPerceptionDiff.h"

#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"
#include "Domains/Perception/McpPerception.h"
#include "EditorViewportClient.h"
#include "Misc/ScopeExit.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"

namespace McpPerception
{
namespace
{
constexpr int32 SavedViewLimit = 8; // saving a ninth name forgets the oldest

TMap<FString, Diff::FSavedView>& SavedViews()
{
    static TMap<FString, Diff::FSavedView> Views; // the game thread's, as every handler runs there
    return Views;
}

// The frame once the view has settled, and the renderer's own noise there. The renderer keeps converging for a while
// after a change (the sky light is captured a few faces a frame, Lumen fills its caches over frames, shaders and
// streaming finish), and a frame read before that differs from one read later where nothing in the level changed; and
// it never draws the same frame twice (temporal anti-aliasing's jitter, denoisers, and on the Linux editor's software
// Vulkan bloom spreading stray values along the frame's bottom and right edges into blocks that land somewhere new
// from read to read). The view is read again, a few frames later each time, at least MinReads times, until two reads
// in a row differ by a mean LDR-FLIP of at most SettledResidual (as a look settles) or no longer differ less than the
// two before (it has come down to its noise), at most MaxSettleReads times and, past MinReads, no longer than
// SettleBudgetSeconds (the reply's settle block says how many reads it took, how long, and whether it settled). OutNow is the last read; OutNoise per pixel
// the largest LDR-FLIP error between successive reads, from the second read on, so what still varies at the end of
// the settling counts as noise and a frame still converging does not leave its first read behind.
constexpr int32 MaxSettleReads = 8;
constexpr int32 FramesBetweenReads = 3;
constexpr double SettleBudgetSeconds = 20.0; // past MinReads, reading stops here whether or not it settled
constexpr double SettledResidual = 0.01;
constexpr double PlateauRatio = 0.9; // a residual this close to the one before it has stopped coming down
constexpr int32 SaveReads = 4;      // a saved frame's noise is gathered over three pairs of reads
constexpr int32 CompareReads = 3;   // a compared frame's over two

bool SettleFrame(const McpInspectHandlers::FMcpViewCapture& First, int32 MinReads, Diff::FViewMeasure& OutNow, TArray<float>& OutNoise,
                 TSharedPtr<FJsonObject>& OutSettle, FString& OutError, FString& OutCode)
{
    OutNow = Diff::MeasureFrame(First);
    OutNoise.Reset();
    double Residual = -1.0, Previous = -1.0;
    bool bSettled = false;
    int32 Reads = 1;
    // The reads in between are of pixels alone, in game view held for all of them: the camera stays put, so the first
    // read's ids hold, and neither a hit proxy pass nor a switch in and out of game view is drawn for each.
    FEditorViewportClient* Client = First.Client;
    FViewport* Viewport = Client ? Client->Viewport : nullptr;
    const bool bSwitch = Viewport && !Client->IsInGameView();
    if (bSwitch)
    {
        Client->SetGameView(true);
    }
    ON_SCOPE_EXIT
    {
        if (bSwitch)
        {
            Client->SetGameView(false);
            Client->Invalidate();
        }
    };
    const double Start = FPlatformTime::Seconds();
    for (; Reads < MaxSettleReads && (Reads < MinReads || (!bSettled && FPlatformTime::Seconds() - Start < SettleBudgetSeconds)); ++Reads)
    {
        McpInspectHandlers::FMcpViewCapture Next = First;
        if (Viewport)
        {
            DrawViewportFramesForMcp(Viewport, Client->GetWorld(), FramesBetweenReads);
            Viewport->ReadPixels(Next.Colors, FReadSurfaceDataFlags(RCM_UNorm));
        }
        if (Next.Colors.Num() != First.Colors.Num())
        {
            OutError = TEXT("The viewport's pixels could not be read again.");
            OutCode = TEXT("CAPTURE_FAILED");
            return false;
        }
        Diff::FViewMeasure Measure = Diff::MeasureFrame(Next);
        TArray<float> Error;
        if (!Diff::PixelFlip(OutNow, Measure, Error, OutError))
        {
            OutCode = TEXT("COMPARE_FAILED");
            return false;
        }
        double Sum = 0.0;
        for (const float Value : Error)
        {
            Sum += Value;
        }
        Previous = Residual;
        Residual = Error.Num() > 0 ? Sum / Error.Num() : 0.0;
        bSettled = Residual <= SettledResidual || (Previous >= 0.0 && Residual >= Previous * PlateauRatio);
        if (Reads >= 2 && OutNoise.Num() == Error.Num())
        {
            for (int32 Index = 0; Index < Error.Num(); ++Index)
            {
                OutNoise[Index] = FMath::Max(OutNoise[Index], Error[Index]);
            }
        }
        else if (Reads >= 2 || MinReads <= 2)
        {
            OutNoise = MoveTemp(Error);
        }
        OutNow = MoveTemp(Measure);
    }
    OutSettle = MakeShared<FJsonObject>();
    OutSettle->SetNumberField(TEXT("reads"), Reads);
    OutSettle->SetNumberField(TEXT("residual"), McpRoundTo(Residual, 10000.0));
    OutSettle->SetBoolField(TEXT("settled"), bSettled);
    OutSettle->SetNumberField(TEXT("seconds"), McpRoundTo(FPlatformTime::Seconds() - Start, 10.0));
    return true;
}
} // namespace

bool SavedViewExposure(const FString& Name, float& OutExposure)
{
    const Diff::FSavedView* Saved = SavedViews().Find(Name);
    OutExposure = Saved ? Saved->Exposure : 0.f;
    return Saved && Saved->bExposure;
}

bool PrepareViewDiff(const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FJsonObject>& OutCamera, FString& OutError, FString& OutCode)
{
    OutCamera = Payload;
    const FString Name = GetJsonStringField(Payload, TEXT("compareWith"));
    if (Name.IsEmpty())
    {
        return true;
    }
    const Diff::FSavedView* Saved = SavedViews().Find(Name);
    if (!Saved)
    {
        TArray<FString> Names;
        SavedViews().GetKeys(Names);
        OutError = FString::Printf(TEXT("No frame is saved as '%s' (saved: %s); describe_view saveAs keeps one until the editor closes."),
                                   *Name, Names.Num() > 0 ? *FString::Join(Names, TEXT(", ")) : TEXT("none"));
        OutCode = TEXT("VIEW_BASELINE_NOT_FOUND");
        return false;
    }
    double Fov = Saved->Fov;
    if (!ExtractVectorField(Payload, TEXT("location"), Saved->Location).Equals(Saved->Location, 0.5) ||
        !ExtractRotatorField(Payload, TEXT("rotation"), Saved->Rotation).Equals(Saved->Rotation, 0.05f) ||
        (Payload->TryGetNumberField(TEXT("fov"), Fov) && !FMath::IsNearlyEqual(Fov, double(Saved->Fov), 0.01)))
    {
        OutError = FString::Printf(TEXT("'%s' was taken from location (%.0f, %.0f, %.0f), rotation (pitch %.1f, yaw %.1f, roll "
                                        "%.1f), fov %.1f; leave location, rotation and fov out to compare from there."), *Name,
                                   Saved->Location.X, Saved->Location.Y, Saved->Location.Z, Saved->Rotation.Pitch, Saved->Rotation.Yaw,
                                   Saved->Rotation.Roll, Saved->Fov);
        OutCode = TEXT("CAMERA_MOVED");
        return false;
    }
    // The capture reads only these three; the field of view too, since the editor resets it when it restarts.
    OutCamera = MakeShared<FJsonObject>();
    OutCamera->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Saved->Location));
    OutCamera->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(Saved->Rotation));
    OutCamera->SetNumberField(TEXT("fov"), Saved->Fov);
    return true;
}

bool DiffView(const TSharedPtr<FJsonObject>& Payload, const McpInspectHandlers::FMcpViewCapture& View,
              TSharedPtr<FJsonObject>& OutChange, FString& OutError, FString& OutCode)
{
    const FString SaveName = GetJsonStringField(Payload, TEXT("saveAs"));
    Diff::FViewMeasure Now;
    TArray<float> Noise;
    TSharedPtr<FJsonObject> Settle;
    if (!SettleFrame(View, SaveName.IsEmpty() ? CompareReads : SaveReads, Now, Noise, Settle, OutError, OutCode))
    {
        return false;
    }
    const FString CompareName = GetJsonStringField(Payload, TEXT("compareWith"));
    if (const Diff::FSavedView* Saved = CompareName.IsEmpty() ? nullptr : SavedViews().Find(CompareName))
    {
        if (Saved->Frame.Size != Now.Size)
        {
            OutError = FString::Printf(TEXT("The viewport is %d x %d pixels; '%s' was saved at %d x %d. Save a frame at this size."),
                                       Now.Size.X, Now.Size.Y, *CompareName, Saved->Frame.Size.X, Saved->Frame.Size.Y);
            OutCode = TEXT("VIEW_SIZE_CHANGED");
            return false;
        }
        if (!FMath::IsNearlyEqual(Saved->Fov, View.Client->ViewFOV, 0.01f))
        {
            OutError = FString::Printf(TEXT("The viewport's field of view is %.1f degrees; '%s' was taken at %.1f."),
                                       View.Client->ViewFOV, *CompareName, Saved->Fov);
            OutCode = TEXT("CAMERA_MOVED");
            return false;
        }
        OutChange = Diff::CompareFrames(CompareName, *Saved, Now, &Noise, OutError);
        if (!OutChange)
        {
            OutCode = TEXT("COMPARE_FAILED");
            return false;
        }
        OutChange->SetObjectField(TEXT("settle"), Settle);
    }
    if (SaveName.IsEmpty())
    {
        return true;
    }
    static uint64 Saves = 0;
    Diff::FSavedView Entry;
    Entry.NoiseFlip = MoveTemp(Noise);
    Entry.bExposure = FViewExposureHold::Current(Entry.Exposure);
    Entry.Frame = MoveTemp(Now);
    Entry.Location = View.Client->GetViewLocation();
    Entry.Rotation = View.Client->GetViewRotation();
    Entry.Fov = View.Client->ViewFOV;
    Entry.Order = ++Saves;
    TMap<FString, Diff::FSavedView>& Views = SavedViews();
    if (!Views.Contains(SaveName) && Views.Num() >= SavedViewLimit)
    {
        FString Oldest;
        uint64 OldestOrder = MAX_uint64;
        for (const TPair<FString, Diff::FSavedView>& Pair : Views)
        {
            Oldest = Pair.Value.Order < OldestOrder ? Pair.Key : Oldest;
            OldestOrder = FMath::Min(OldestOrder, Pair.Value.Order);
        }
        Views.Remove(Oldest);
    }
    Views.Add(SaveName, MoveTemp(Entry));
    return true;
}
} // namespace McpPerception
