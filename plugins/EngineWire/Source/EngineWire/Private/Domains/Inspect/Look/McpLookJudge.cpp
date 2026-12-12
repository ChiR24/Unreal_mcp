// Copyright (c) 2025 EngineWire Contributors
//
// Looks (McpLook.h): two frames compared with FLIP, the report of where they differ and which actors are there, and the
// looksLike assertion.

#include "Domains/Inspect/Look/McpLook.h"

#include "CollisionQueryParams.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include MCP_HIT_RESULT_HEADER
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "GameFramework/Actor.h"
#include "Misc/App.h"

namespace McpLook
{
namespace
{
// The direction through pixel (X, Y) of View, as the capture projects it (horizontal field of view, square pixels).
FVector PixelRay(const FView& View, double X, double Y)
{
    const double TanHalf = FMath::Tan(FMath::DegreesToRadians(View.Fov * 0.5));
    const double Nx = (2.0 * (X + 0.5) / View.Size.X - 1.0) * TanHalf;
    const double Ny = (1.0 - 2.0 * (Y + 0.5) / View.Size.Y) * TanHalf * View.Size.Y / View.Size.X;
    const FRotationMatrix Axes(View.Rotation);
    return (Axes.GetUnitAxis(EAxis::X) + Axes.GetUnitAxis(EAxis::Y) * Nx + Axes.GetUnitAxis(EAxis::Z) * Ny).GetSafeNormal();
}

// The actor drawn at pixel (X, Y): the first thing a visibility trace through it hits.
AActor* ActorAt(UWorld* World, const FView& View, double X, double Y)
{
    if (!World)
    {
        return nullptr;
    }
    FCollisionQueryParams Params(SCENE_QUERY_STAT(McpLookActorAt), true);
    FHitResult Hit;
    const FVector Start = View.Location;
    return World->LineTraceSingleByChannel(Hit, Start, Start + PixelRay(View, X, Y) * 1.0e7, ECC_Visibility, Params) ? Hit.GetActor() : nullptr;
}

FString ActorText(const AActor* Actor)
{
    return Actor ? Actor->GetActorLabel() : FString(TEXT("(sky or nothing)"));
}
} // namespace

bool ReadPixelsPerDegree(const TSharedPtr<FJsonObject>& Payload, const FIntPoint& Size, float Fov, double& OutPpd, FString& OutError)
{
    // One of them says how far the frame is viewed: taking one and ignoring the other would judge at a distance the
    // caller did not ask for.
    const bool bPpd = Payload.IsValid() && Payload->HasField(TEXT("ppd"));
    const bool bViewing = Payload.IsValid() && Payload->HasField(TEXT("viewing"));
    const FString From = Payload.IsValid() ? GetJsonStringField(Payload, TEXT("ppdFrom")) : FString();
    if ((bPpd && (bViewing || !From.IsEmpty())) || (bViewing && From.Equals(TEXT("fov"), ESearchCase::IgnoreCase)))
    {
        OutError = TEXT("ppd, viewing and ppdFrom fov each set how far the frame is viewed: give one of them");
        return false;
    }
    double Ppd = 0.0;
    if (Payload.IsValid() && Payload->TryGetNumberField(TEXT("ppd"), Ppd))
    {
        OutPpd = Ppd;
    }
    else if (Payload.IsValid() && GetJsonStringField(Payload, TEXT("ppdFrom")).Equals(TEXT("fov"), ESearchCase::IgnoreCase))
    {
        OutPpd = McpFlip::PixelsPerDegreeFromFov(Size.X, Fov);
    }
    else
    {
        const TSharedPtr<FJsonObject>* Viewing = nullptr;
        double Distance = 0.7, DisplayPx = 3840.0, DisplayM = 0.7;
        if (Payload.IsValid() && Payload->TryGetObjectField(TEXT("viewing"), Viewing) && Viewing)
        {
            (*Viewing)->TryGetNumberField(TEXT("distanceM"), Distance);
            (*Viewing)->TryGetNumberField(TEXT("displayWidthPx"), DisplayPx);
            (*Viewing)->TryGetNumberField(TEXT("displayWidthM"), DisplayM);
            if (!(Distance > 0.0 && DisplayPx > 0.0 && DisplayM > 0.0))
            {
                OutError = TEXT("viewing's distanceM, displayWidthPx and displayWidthM must be positive");
                return false;
            }
        }
        // The frame fills the display's width: each of its pixels covers DisplayPx / width display pixels.
        OutPpd = McpFlip::PixelsPerDegreeFromMonitor(Distance, DisplayPx, DisplayM) * double(Size.X) / DisplayPx;
    }
    if (!(OutPpd > 0.0) || OutPpd > 1000.0)
    {
        OutError = FString::Printf(TEXT("pixels per degree must be in (0, 1000]; got %g"), OutPpd);
        return false;
    }
    return true;
}

bool Compare(const TArray<FLinearColor>& Reference, const TArray<FLinearColor>& Test, const FIntPoint& Size, ESource Source,
             double Ppd, McpFlip::ETone Tone, McpFlip::FResult& Out, FString& OutError)
{
    if (Source == ESource::Hdr)
    {
        McpFlip::FHdrOptions Options;
        Options.Tone = Tone;
        return McpFlip::Hdr(Reference, Test, Size, Ppd, Options, Out, OutError);
    }
    return McpFlip::Ldr(Reference, Test, Size, Ppd, Out, OutError);
}

TSharedPtr<FJsonObject> Report(const McpFlip::FResult& Result, UWorld* World, const FView* View, float RegionThreshold)
{
    const auto Round = [](double Value) { return McpRoundTo(Value, 10000.0); };
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("metric"), Result.bHdr ? TEXT("HDR-FLIP") : TEXT("LDR-FLIP"));
    Out->SetNumberField(TEXT("mean"), Round(Result.Stats.Mean));
    Out->SetNumberField(TEXT("weightedMedian"), Round(Result.Stats.WeightedMedian));
    Out->SetNumberField(TEXT("weightedFirstQuartile"), Round(Result.Stats.WeightedFirstQuartile));
    Out->SetNumberField(TEXT("weightedThirdQuartile"), Round(Result.Stats.WeightedThirdQuartile));
    Out->SetNumberField(TEXT("p95"), Round(Result.Stats.P95));
    Out->SetNumberField(TEXT("p99"), Round(Result.Stats.P99));
    Out->SetNumberField(TEXT("min"), Round(Result.Stats.Min));
    Out->SetNumberField(TEXT("max"), Round(Result.Stats.Max));
    if (Result.NonFinitePixels > 0)
    {
        Out->SetNumberField(TEXT("nonFinitePixels"), Result.NonFinitePixels);
    }
    TSharedPtr<FJsonObject> Above = MakeShared<FJsonObject>();
    for (const float Threshold : {0.1f, 0.25f, 0.5f})
    {
        Above->SetNumberField(FString::Printf(TEXT("%g"), Threshold), Round(McpFlip::FractionAbove(Result.Error, Threshold)));
    }
    Out->SetObjectField(TEXT("shareAbove"), Above);
    Out->SetNumberField(TEXT("pixelsPerDegree"), McpRoundTo(Result.PixelsPerDegree, 100.0));
    if (Result.bHdr)
    {
        Out->SetStringField(TEXT("toneMapper"), McpFlip::ToneName(Result.Tone));
        Out->SetNumberField(TEXT("startExposure"), McpRoundTo(Result.StartExposure, 1000.0));
        Out->SetNumberField(TEXT("stopExposure"), McpRoundTo(Result.StopExposure, 1000.0));
        Out->SetNumberField(TEXT("exposures"), Result.NumExposures);
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 RegionsFound = 0;
    for (const McpFlip::FRegion& Region : McpFlip::Regions(Result.Error, Result.Size, RegionThreshold, 8, 4, &RegionsFound))
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        TSharedPtr<FJsonObject> Box = MakeShared<FJsonObject>();
        Box->SetNumberField(TEXT("x"), Region.Box.Min.X);
        Box->SetNumberField(TEXT("y"), Region.Box.Min.Y);
        Box->SetNumberField(TEXT("width"), Region.Box.Width());
        Box->SetNumberField(TEXT("height"), Region.Box.Height());
        Row->SetObjectField(TEXT("box"), Box);
        Row->SetNumberField(TEXT("pixels"), Region.Pixels);
        Row->SetNumberField(TEXT("share"), Round(double(Region.Pixels) / FMath::Max(1, Result.Error.Num())));
        Row->SetNumberField(TEXT("meanError"), Round(Region.MeanError));
        Row->SetNumberField(TEXT("maxError"), Round(Region.MaxError));
        if (World && View)
        {
            // The actor at the region's worst pixel, and at its centre when that is another one.
            const AActor* AtPeak = ActorAt(World, *View, Region.Peak.X, Region.Peak.Y);
            const FIntPoint Centre = Region.Box.Min + (Region.Box.Max - Region.Box.Min) / 2;
            const AActor* AtCentre = ActorAt(World, *View, Centre.X, Centre.Y);
            TArray<FString> Actors = {ActorText(AtPeak)};
            if (AtCentre != AtPeak)
            {
                Actors.Add(ActorText(AtCentre));
            }
            Row->SetArrayField(TEXT("actors"), McpHandlerUtils::ToJsonStringArray(Actors));
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetNumberField(TEXT("regionThreshold"), RegionThreshold);
    Out->SetArrayField(TEXT("regions"), Rows);
    if (RegionsFound > Rows.Num())
    {
        Out->SetNumberField(TEXT("regionCount"), RegionsFound);
        Out->SetBoolField(TEXT("regionsTruncated"), true); // the 8 with the most error are listed
    }
    return Out;
}

bool JudgeLooksLike(UWorld* World, const FString& Camera, const FString& Baseline, double Threshold, FString& OutActual, bool& bOutUnknown,
                    TSharedPtr<FJsonObject>& OutNextCall)
{
    bOutUnknown = true;
    FView Kept;
    TArray<FLinearColor> Reference;
    TSharedPtr<FJsonObject> Meta;
    FString Code, Error;
    if (!Load(Baseline, Kept, Reference, Meta, Code, Error))
    {
        OutActual = Error;
        TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
        Params->SetStringField(TEXT("name"), Baseline);
        Params->SetStringField(TEXT("camera"), Camera);
        OutNextCall = Code == TEXT("LOOK_NOT_FOUND") ? McpHandlerUtils::MakeExecuteCall(TEXT("inspect"), TEXT("capture_look"), Params) : nullptr;
        return false;
    }
    if (!FApp::CanEverRender())
    {
        OutActual = TEXT("this editor does not render (-nullrhi), so no frame can be compared");
        return false;
    }
    // "pose" (when no actor is so named): the look's own view, the pose and camera settings it was kept at, as the
    // looks a compiler keeps of the view it solved for, which no camera actor stands at.
    const bool bPose = Camera.Equals(TEXT("pose"), ESearchCase::IgnoreCase) && !FindActorByNameInWorldForMcp(World, Camera, true);
    FView View = Kept;
    if (!bPose && !CameraView(World, Camera, Kept.Size.X, double(Kept.Size.X) / FMath::Max(1, Kept.Size.Y), View, Code, Error))
    {
        OutActual = Error;
        return false;
    }
    View.Size = Kept.Size; // the frame the baseline was kept at, whatever the camera's shape is now
    View.Source = Kept.Source;
    double Mean = 0.0;
    const bool bSame = JudgeFrame(World, View, Reference, Baseline, Threshold, OutActual, bOutUnknown, Mean);
    TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
    Params->SetStringField(TEXT("name"), Baseline);
    Params->SetStringField(TEXT("camera"), Camera);
    OutNextCall = bOutUnknown ? nullptr : McpHandlerUtils::MakeExecuteCall(TEXT("inspect"), TEXT("diff_look"), Params);
    return bSame;
}

bool LookChanged(const McpFlip::FResult& Result, double Threshold, double RegionShare, FString* OutWhy)
{
    RegionShare = RegionShare < 0.0 ? DefaultRegionShare : RegionShare;
    const int32 Frame = FMath::Max(1, Result.Size.X * Result.Size.Y);
    const TArray<McpFlip::FRegion> Areas = McpFlip::Regions(Result.Error, Result.Size, 0.5f, 8);
    const McpFlip::FRegion* Widest = nullptr;
    for (const McpFlip::FRegion& Area : Areas)
    {
        Widest = !Widest || Area.Pixels > Widest->Pixels ? &Area : Widest;
    }
    const double Share = Widest ? double(Widest->Pixels) / Frame : 0.0;
    if (OutWhy)
    {
        *OutWhy = Widest ? FString::Printf(TEXT("its widest perceptible difference covers %.2f%% of the frame (pixels %d,%d to %d,%d; allowed %.2f%%)"),
                                           100.0 * Share, Widest->Box.Min.X, Widest->Box.Min.Y, Widest->Box.Max.X, Widest->Box.Max.Y, 100.0 * RegionShare)
                         : FString();
    }
    return Result.Stats.Mean > Threshold || Share >= RegionShare;
}

bool JudgeFrame(UWorld* World, const FView& View, const TArray<FLinearColor>& Reference, const FString& Baseline, double Threshold,
                FString& OutActual, bool& bOutUnknown, double& OutMean, double RegionShare)
{
    bOutUnknown = true;
    double Ppd = 0.0;
    FString Error;
    if (!ReadPixelsPerDegree(nullptr, View.Size, View.Fov, Ppd, Error))
    {
        OutActual = Error;
        return false;
    }
    const FSettledCapture Settled = CaptureSettled(World, View, DefaultWarmupFrames, Ppd);
    const TArray<FLinearColor>& Test = Settled.Pixels;
    McpFlip::FResult Result;
    if (Test.Num() == 0 || !Compare(Reference, Test, View.Size, View.Source, Ppd, McpFlip::ETone::Aces, Result, Error))
    {
        OutActual = Test.Num() == 0 ? FString(TEXT("the capture came back empty")) : Error;
        return false;
    }
    bOutUnknown = false;
    OutMean = Result.Stats.Mean;
    const TArray<McpFlip::FRegion> Worst = McpFlip::Regions(Result.Error, Result.Size, 0.5f, 1);
    OutActual = FString::Printf(TEXT("mean %s %.4f against '%s' (allowed %.4f)"), Result.bHdr ? TEXT("HDR-FLIP") : TEXT("LDR-FLIP"),
                                Result.Stats.Mean, *Baseline, Threshold);
    if (Worst.Num() > 0)
    {
        const AActor* Actor = ActorAt(World, View, Worst[0].Peak.X, Worst[0].Peak.Y);
        OutActual += FString::Printf(TEXT("; the largest difference is around %s (pixels %d,%d to %d,%d)"), *ActorText(Actor), Worst[0].Box.Min.X,
                                     Worst[0].Box.Min.Y, Worst[0].Box.Max.X, Worst[0].Box.Max.Y);
    }
    FString Area;
    const bool bChanged = LookChanged(Result, Threshold, RegionShare, &Area);
    OutActual += Area.IsEmpty() ? FString() : TEXT("; ") + Area;
    OutActual += Settled.NotSettledWhy.IsEmpty() ? FString() : TEXT("; the frame may be incomplete: ") + Settled.NotSettledWhy;
    return !bChanged;
}
} // namespace McpLook
