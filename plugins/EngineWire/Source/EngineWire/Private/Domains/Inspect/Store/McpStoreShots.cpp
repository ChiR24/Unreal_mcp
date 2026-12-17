// Copyright (c) 2025 EngineWire Contributors
//
// inspect compile_store_shots and audit_store_shots (McpStoreShots.h, McpStoreSpec.h): candidate views round the
// subjects, each scored by what it shows of each (in frame, sight lines clear, at a readable size), chosen by the lazy
// greedy over the storefront objective with each frame graded as drawn only when it reaches the top, rendered at store
// resolution, and the files held to the store's spec.
#include "Domains/Inspect/Store/McpStoreShots.h"

#include "CollisionQueryParams.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Look/McpLookCamera.h"
#include "Domains/Inspect/Look/McpLookReply.h"
#include "Domains/Inspect/Store/McpStoreSpec.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Image/McpFlip.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#include "Domains/Inspect/Store/McpStoreShotsViews.h"

namespace McpStoreShots
{
bool HandleCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                   TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    using namespace McpStoreShots::Views;
    const double Began = FPlatformTime::Seconds();
    if (McpLook::RefuseNoRender(Bridge, RequestId, Socket))
    {
        return true;
    }
    UWorld* World = McpLook::LookWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No world to look at."), TEXT("NO_WORLD"));
        return true;
    }
    FString Error;
    const FString Name = GetJsonStringField(Payload, TEXT("name"));
    if (!McpLook::ValidName(Name, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<FSubject> Subjects;
    TArray<FString> Missing;
    if (!ReadSubjects(*World, Payload, Subjects, Missing, Error))
    {
        if (Missing.Num() > 0)
        {
            TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
            Details->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
            Bridge.SendAutomationResponse(Socket, RequestId, false, FString::Printf(TEXT("Not in the level: %s."),
                                          *FString::Join(Missing, TEXT(", "))), Details, TEXT("ACTOR_NOT_FOUND"));
            return true;
        }
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    int64 Asked[4] = {5, 1920, 1080, 128}; // count, width, height, previewWidth: whole numbers, refused rather than cut to one
    if (!ReadWhole(Payload, TEXT("count"), 1, MaxShots, Asked[0], Error) || !ReadWhole(Payload, TEXT("width"), 320, 3840, Asked[1], Error) ||
        !ReadWhole(Payload, TEXT("height"), 180, 2160, Asked[2], Error) || !ReadWhole(Payload, TEXT("previewWidth"), 0, 512, Asked[3], Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const int32 Count = int32(Asked[0]), Width = int32(Asked[1]), Height = int32(Asked[2]), PreviewWidth = int32(Asked[3]);
    const double Fov = GetJsonNumberField(Payload, TEXT("fov"), 60.0);
    const double Clearance = GetJsonNumberField(Payload, TEXT("clearanceCm"), 30.0);
    const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    FProblem Problem;
    Problem.Count = Count;
    Problem.Diversity = GetJsonNumberField(Payload, TEXT("diversity"), Problem.Diversity);
    Problem.Quality = PreviewWidth > 0 ? GetJsonNumberField(Payload, TEXT("quality"), Problem.Quality) : 0.0;
    if (Width % 8 || Height % 8 || Fov < 10.0 || Fov > 120.0 || Clearance < 0.0 || Clearance > 500.0 || Problem.Diversity < 0.0 ||
        Problem.Diversity > 10.0 || Problem.Quality < 0.0 || Problem.Quality > 10.0 || (PreviewWidth != 0 && PreviewWidth < 64))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("count is 1-%d; width 320-3840 and height 180-2160, each a "
                                   "multiple of 8; fov 10-120; clearanceCm 0-500; diversity and quality 0-10; previewWidth 0 or 64-512."), MaxShots),
                                   TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FSpec Spec;
    if (!ReadSpec(Payload, Spec, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FString Folder;
    if (!ResolveFolder(GetJsonStringField(Payload, TEXT("outputDir")), FString(TEXT("EngineWire/StoreShots")) / Name, Folder, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
        return true;
    }
    const bool bReplace = GetJsonBoolField(Payload, TEXT("replace"), false);
    const TArray<FString> Earlier = ImagesIn(Folder).FilterByPredicate([&Name](const FString& File) { return IsShotOf(File, Name); });
    if (!bDryRun && Earlier.Num() > 0 && !bReplace)
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s already holds shots named %s_: send replace true to "
                                   "draw them again."), *Folder, *Name), TEXT("NAME_TAKEN"));
        return true;
    }

    FLensModel Lens;
    Lens.TanH = FMath::Tan(FMath::DegreesToRadians(Fov) / 2.0);
    Lens.TanV = Lens.TanH * Height / Width;
    int32 Rejected = 0;
    const TArray<FCandidate> All = Candidates(*World, Subjects, Lens, Clearance, Rejected);
    // q per candidate and subject; a candidate that shows nothing is dropped.
    TArray<FCandidate> Views;
    for (const FCandidate& View : All)
    {
        TArray<double> Row;
        double Best = 0.0, Size = 0.0;
        for (const FSubject& Subject : Subjects)
        {
            Row.Add(Shows(*World, Subject, View, Lens, Size));
            Best = FMath::Max(Best, Row.Last());
        }
        if (Best > 0.0)
        {
            Views.Add(View);
            Problem.Coverage.Add(MoveTemp(Row));
        }
    }
    if (Views.Num() == 0)
    {
        TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
        Details->SetNumberField(TEXT("candidates"), All.Num());
        Details->SetNumberField(TEXT("rejected"), Rejected);
        Bridge.SendAutomationResponse(Socket, RequestId, false, TEXT("No view round the subjects shows any of them in clear sight with "
                                      "the camera out of geometry."), Details, TEXT("NO_VIEW"));
        return true;
    }
    for (const FSubject& Subject : Subjects)
    {
        Problem.Weights.Add(Subject.Weight);
    }
    if (Problem.Diversity > 0.0)
    {
        Problem.Similarity = Likeness(Subjects, Views);
    }
    const FIntPoint Preview(PreviewWidth, FMath::Max(8, FMath::RoundToInt(PreviewWidth * double(Height) / Width / 8.0) * 8));
    TMap<int32, McpStoreShots::FExposure> Previews;
    // One small camera, moved to each view the lazy queue brings to the top: a cut each time, so eye adaptation snaps to
    // the view as a shot's first frame would, without a capture made and torn down for every frame graded.
    TUniquePtr<McpLook::FFrameCamera> Previewer;
    FString NotGradedWhy; // a preview that could not be drawn: no view is then ranked by a grade the others lack
    if (Problem.Quality > 0.0)
    {
        Problem.Grade = [&](int32 V) {
            if (!Previewer)
            {
                McpLook::FCameraOptions Options;
                Options.bTemporal = false;
                Previewer = MakeUnique<McpLook::FFrameCamera>(*World, Views[V].Location, Views[V].Rotation, static_cast<float>(Fov), Preview, Options);
            }
            Previewer->MoveTo(Views[V].Location, Views[V].Rotation);
            const TArray<FLinearColor> Frame = NotGradedWhy.IsEmpty() ? Previewer->Draw(SCS_FinalColorLDR, 1) : TArray<FLinearColor>();
            if (Frame.IsEmpty())
            {
                NotGradedWhy = NotGradedWhy.IsEmpty() ? Previewer->NotDrawnWhy() : NotGradedWhy;
                return 0.0;
            }
            const FExposure Exposure = ExposureOf(Frame);
            Previews.Add(V, Exposure);
            return Exposure.Grade;
        };
    }
    FSelection Selection = Select(Problem);
    Previewer.Reset();
    if (!NotGradedWhy.IsEmpty())
    {
        Problem.Quality = 0.0, Problem.Grade = nullptr; // chosen again on coverage and diversity alone
        Previews.Reset();
        Selection = Select(Problem);
    }

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Name);
    TArray<TSharedPtr<FJsonValue>> Shots, Files;
    TArray<FString> Written, Staged; // the shots as they will be named in Folder, and as drawn into the staging folder
    const FIntPoint Size(Width, Height);
    const FString Staging = StagingFolder(Folder, Name);
    for (int32 K = 0; K < Selection.Picks.Num(); ++K)
    {
        const FPick& Pick = Selection.Picks[K];
        const FCandidate& View = Views[Pick.View];
        TSharedPtr<FJsonObject> Shot = MakeShared<FJsonObject>();
        Shot->SetNumberField(TEXT("index"), K + 1);
        Shot->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(View.Location));
        Shot->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(View.Rotation));
        Shot->SetNumberField(TEXT("fov"), Fov);
        Shot->SetStringField(TEXT("aimedAt"), View.Target < Subjects.Num() ? Subjects[View.Target].Label : FString(TEXT("the group")));
        Shot->SetNumberField(TEXT("gain"), Rounded(Pick.Gain));
        if (const FExposure* Graded = Previews.Find(Pick.View))
        {
            Shot->SetNumberField(TEXT("grade"), Rounded(Graded->Grade));
        }
        TArray<TSharedPtr<FJsonValue>> Seen;
        for (int32 I = 0; I < Subjects.Num(); ++I)
        {
            if (Problem.Coverage[Pick.View][I] > 0.0)
            {
                TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
                Row->SetStringField(TEXT("subject"), Subjects[I].Label);
                Row->SetNumberField(TEXT("q"), Rounded(Problem.Coverage[Pick.View][I]));
                Seen.Add(MakeShared<FJsonValueObject>(Row));
            }
        }
        Shot->SetArrayField(TEXT("shows"), Seen);
        if (!bDryRun)
        {
            const McpLook::FSettledCapture Settled = McpLook::CaptureSettled(World, ViewOf(View, Fov, Size), McpLook::DefaultWarmupFrames,
                                                                             McpFlip::PixelsPerDegreeFromFov(Width, Fov));
            FString Path;
            const bool bWrote = Settled.Pixels.Num() > 0 &&
                                McpLook::WriteCapture(Staging / FString::Printf(TEXT("%s_%02d"), *Name, K + 1), Settled.Pixels, Size, McpLook::ESource::Ldr, Path, Error);
            Staged.Add(Path); // a write that failed part way leaves a file, which Unstage takes away with the rest
            if (!bWrote)
            {
                Unstage(Staging, Staged);
                Bridge.SendAutomationError(Socket, RequestId, (Settled.Pixels.Num() == 0 ? FString(TEXT("A shot's capture came back empty")) : Error) +
                                           TEXT("; the earlier shots are kept."), TEXT("CAPTURE_FAILED"));
                return true;
            }
            Written.Add(Folder / FPaths::GetCleanFilename(Path));
            Shot->SetStringField(TEXT("file"), Written.Last());
            Shot->SetBoolField(TEXT("settled"), Settled.bSettled);
            Files.Add(MakeShared<FJsonValueString>(Written.Last()));
        }
        Shots.Add(MakeShared<FJsonValueObject>(Shot));
    }
    Result->SetArrayField(TEXT("shots"), Shots);
    Result->SetArrayField(TEXT("subjects"), CoveredRows(Subjects, Selection));
    Result->SetObjectField(TEXT("solver"), SolverReport(Selection, Problem, Views.Num(), Rejected + (All.Num() - Views.Num())));
    Result->SetNumberField(TEXT("width"), Width);
    Result->SetNumberField(TEXT("height"), Height);
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    int32 Findings = 0;
    if (!bDryRun)
    {
        FString Manifest;
        const bool bManifest = WriteManifest(Staging, Name, World->GetOutermost()->GetName(), Size, Shots, Manifest, Error);
        Staged.Add(Manifest); // written or not: a manifest written part way goes with the rest
        if (!bManifest || !PutInPlace(Folder, Name, Earlier, Staged, Error))
        {
            Unstage(Staging, Staged);
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The shots were drawn but not put in place: %s."), *Error), TEXT("CAPTURE_FAILED"));
            return true;
        }
        Result->SetStringField(TEXT("outputDir"), Folder);
        Result->SetArrayField(TEXT("files"), Files);
        Result->SetStringField(TEXT("manifest"), Folder / FPaths::GetCleanFilename(Manifest));
        Result->SetObjectField(TEXT("audit"), AuditFiles(Written, Spec, Findings));
    }
    if (!NotGradedWhy.IsEmpty())
    {
        McpHandlerUtils::AppendWarning(Result, FString::Printf(TEXT("No view was graded for exposure (a preview could not be drawn: %s): the "
                                                                    "set was chosen on coverage and diversity alone."), *NotGradedWhy));
    }
    TSharedPtr<FJsonObject> Details = MakeShared<FJsonObject>();
    Details->SetNumberField(TEXT("ms"), FMath::RoundToInt((FPlatformTime::Seconds() - Began) * 1000.0));
    Result->SetObjectField(TEXT("details"), Details);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    const FString Message = FString::Printf(TEXT("%s %d storefront shots of %d subjects from %d views: objective %.3f, at least %.0f%% of the best "
                                                 "%d (bound %.3f)%s."),
                                            bDryRun ? TEXT("Would draw") : TEXT("Drew"), Selection.Picks.Num(), Subjects.Num(), Views.Num(),
                                            Selection.Value, Selection.Certified * 100.0, Count, Selection.Bound,
                                            bDryRun ? TEXT("") : *FString::Printf(TEXT("; store spec %s"), Findings == 0 ? TEXT("met") : *FString::Printf(TEXT("broken %d times"), Findings)));
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result);
    return true;
}
} // namespace McpStoreShots
