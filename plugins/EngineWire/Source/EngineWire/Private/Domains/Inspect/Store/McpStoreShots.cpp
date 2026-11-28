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

namespace McpStoreShots
{
namespace
{
constexpr int32 MaxSubjects = 32;
constexpr int32 MaxShots = 20;
const double Distances[] = {1.3, 2.1, 3.4};      // times the distance that just fits the target in the frame's height
const double Elevations[] = {6.0, 20.0, 38.0};   // degrees above the target's centre
constexpr int32 Headings = 12;                   // round the target
constexpr double SimilarTurn = 30.0;             // degrees between view directions at which two views are e^-1/2 alike
constexpr double SimilarPlace = 0.35;            // the same for places, as a share of the scene's radius

struct FSubject
{
    AActor* Actor = nullptr;
    FString Label;
    double Weight = 1.0;
    FBox Box;
    FVector Centre = FVector::ZeroVector;
    double Radius = 50.0;
    FCollisionQueryParams Params;
};

struct FCandidate
{
    FVector Location = FVector::ZeroVector;
    FRotator Rotation = FRotator::ZeroRotator;
    int32 Target = INDEX_NONE; // the subject it looks at, Subjects.Num() for the group
};

struct FLensModel
{
    double TanH = 0.577;
    double TanV = 0.325;
};

bool ProjectTo(const FVector& Point, const FVector& Camera, const FRotator& Rotation, const FLensModel& Lens, FVector2D& Out)
{
    const FVector Local = Rotation.UnrotateVector(Point - Camera);
    if (Local.X <= 1.0)
    {
        return false;
    }
    Out = FVector2D(Local.Y / (Local.X * Lens.TanH), Local.Z / (Local.X * Lens.TanV));
    return true;
}

// The share of nine sight lines across Subject (as the camera sees it) that reach it with nothing in between.
double ClearShare(UWorld& World, const FSubject& Subject, const FVector& Camera)
{
    const FVector Extent = Subject.Box.GetExtent();
    const FVector Facing = (Subject.Centre - Camera).GetSafeNormal();
    const FVector Side = FVector::CrossProduct(FMath::Abs(Facing.Z) > 0.99 ? FVector::ForwardVector : FVector::UpVector, Facing).GetSafeNormal();
    const FVector Rise = FVector::CrossProduct(Facing, Side);
    const auto Reach = [&Extent](const FVector& Axis) { return 0.6 * (FMath::Abs(Axis.X) * Extent.X + FMath::Abs(Axis.Y) * Extent.Y + FMath::Abs(Axis.Z) * Extent.Z); };
    int32 Clear = 0;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -1; Column <= 1; ++Column)
        {
            const FVector Point = Subject.Centre + Side * (Column * Reach(Side)) + Rise * (Row * Reach(Rise));
            FHitResult Hit;
            Clear += World.LineTraceSingleByChannel(Hit, Camera, Point, ECC_Visibility, Subject.Params) ? 0 : 1;
        }
    }
    return Clear / 9.0;
}

// The share of the frame that something other than Subject fills close to the camera: fifteen rays across the frame,
// each blocked when it meets a wall or a prop (not the ground: a surface facing up) nearer than a third of the way to
// the subject. A view past the edge of a wall or with a crate in its face shows the subject but is not a picture of it.
double Obstructed(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double Distance)
{
    int32 Blocked = 0, Rays = 0;
    for (int32 Row = -1; Row <= 1; ++Row)
    {
        for (int32 Column = -2; Column <= 2; ++Column)
        {
            const FVector Direction = View.Rotation.RotateVector(FVector(1.0, 0.4 * Column * Lens.TanH, 0.6 * Row * Lens.TanV)).GetSafeNormal();
            FHitResult Hit;
            ++Rays;
            if (World.LineTraceSingleByChannel(Hit, View.Location, View.Location + Direction * (Distance / 3.0), ECC_Visibility, Subject.Params) &&
                Hit.ImpactNormal.Z < 0.7)
            {
                ++Blocked;
            }
        }
    }
    return double(Blocked) / Rays;
}

// q: how well a view shows a subject. Zero out of frame; else the share of it in clear sight, times its size against a
// readable one (a quarter of the frame tall, less again once it overfills the frame), times how near the centre it sits,
// times the share of the frame not filled by something close (Obstructed).
double Shows(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double& OutSize)
{
    FVector2D Screen;
    OutSize = 0.0;
    if (!ProjectTo(Subject.Centre, View.Location, View.Rotation, Lens, Screen) || FMath::Abs(Screen.X) > 0.9 || FMath::Abs(Screen.Y) > 0.9)
    {
        return 0.0;
    }
    const double Distance = FMath::Max(1.0, FVector::Dist(View.Location, Subject.Centre));
    OutSize = Subject.Radius / (Distance * Lens.TanV); // its half height over the frame's
    const double Readable = FMath::Clamp(OutSize / 0.25, 0.0, 1.0) * (OutSize > 1.0 ? 1.0 / OutSize : 1.0);
    if (Readable <= 0.0)
    {
        return 0.0;
    }
    const double Off = FMath::Max(FMath::Abs(Screen.X), FMath::Abs(Screen.Y));
    return Readable * ClearShare(World, Subject, View.Location) * (1.0 - 0.3 * Off * Off) * (1.0 - Obstructed(World, Subject, View, Lens, Distance));
}

double Rounded(double V, double Step = 10000.0)
{
    return FMath::RoundToDouble(V * Step) / Step;
}

// The subjects a payload names (subjects, each weighted by weights in order, default 1), and every actor with tag.
bool ReadSubjects(UWorld& World, const TSharedPtr<FJsonObject>& Payload, TArray<FSubject>& Out, TArray<FString>& OutMissing, FString& OutError)
{
    TArray<TPair<FString, double>> Named;
    const TArray<FString> Names = McpHandlerUtils::GetStringArrayField(Payload, TEXT("subjects"));
    const TArray<TSharedPtr<FJsonValue>>* Weights = nullptr;
    Payload->TryGetArrayField(TEXT("weights"), Weights);
    if (Weights && Weights->Num() != Names.Num())
    {
        OutError = FString::Printf(TEXT("weights has %d entries for %d subjects: one each, in order."), Weights->Num(), Names.Num());
        return false;
    }
    for (int32 I = 0; I < Names.Num(); ++I)
    {
        Named.Add({Names[I], Weights ? (*Weights)[I]->AsNumber() : 1.0});
    }
    const FString Tag = GetJsonStringField(Payload, TEXT("tag"));
    TArray<TPair<AActor*, double>> Actors;
    for (const TPair<FString, double>& Name : Named)
    {
        AActor* Actor = Name.Key.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(&World, Name.Key, true);
        if (!Actor)
        {
            OutMissing.Add(Name.Key);
            continue;
        }
        if (Name.Value <= 0.0 || Name.Value > 100.0)
        {
            OutError = FString::Printf(TEXT("%s has weight %g: weights are above 0 and at most 100."), *Name.Key, Name.Value);
            return false;
        }
        if (!Actors.ContainsByPredicate([Actor](const TPair<AActor*, double>& P) { return P.Key == Actor; }))
        {
            Actors.Add({Actor, Name.Value});
        }
    }
    if (!Tag.IsEmpty())
    {
        for (TActorIterator<AActor> It(&World); It; ++It)
        {
            if (It->ActorHasTag(FName(*Tag)) && !Actors.ContainsByPredicate([&](const TPair<AActor*, double>& P) { return P.Key == *It; }))
            {
                Actors.Add({*It, 1.0});
            }
        }
    }
    if (OutMissing.Num() > 0)
    {
        return false;
    }
    if (Actors.Num() == 0 || Actors.Num() > MaxSubjects)
    {
        OutError = FString::Printf(TEXT("Name 1 to %d subjects (subjects, or tag): %d found."), MaxSubjects, Actors.Num());
        return false;
    }
    for (const TPair<AActor*, double>& Pair : Actors)
    {
        FSubject Subject;
        Subject.Actor = Pair.Key;
        Subject.Label = Pair.Key->GetActorLabel();
        Subject.Weight = Pair.Value;
        FVector Origin, Extent;
        Pair.Key->GetActorBounds(true, Origin, Extent);
        if (Extent.IsNearlyZero())
        {
            OutError = FString::Printf(TEXT("%s draws nothing to show."), *Subject.Label);
            return false;
        }
        Subject.Box = FBox::BuildAABB(Origin, Extent);
        Subject.Centre = Origin;
        Subject.Radius = Extent.Size();
        Subject.Params = FCollisionQueryParams(SCENE_QUERY_STAT(McpStoreShotSight), true);
        TArray<AActor*> Attached;
        Pair.Key->GetAttachedActors(Attached);
        Attached.Add(Pair.Key);
        Subject.Params.AddIgnoredActors(Attached);
        Out.Add(MoveTemp(Subject));
    }
    return true;
}

// Rings of views round each subject and round the group, kept where a sphere of Clearance is clear of everything.
TArray<FCandidate> Candidates(UWorld& World, const TArray<FSubject>& Subjects, const FLensModel& Lens, double Clearance, int32& OutRejected)
{
    TArray<TPair<FVector, double>> Targets;
    FBox All(ForceInit);
    for (const FSubject& Subject : Subjects)
    {
        Targets.Add({Subject.Centre, Subject.Radius});
        All += Subject.Box;
    }
    if (Subjects.Num() > 1)
    {
        Targets.Add({All.GetCenter(), All.GetExtent().Size()});
    }
    const double HalfV = FMath::Atan(Lens.TanV);
    const FCollisionQueryParams Open(SCENE_QUERY_STAT(McpStoreShotClear), false);
    TArray<FCandidate> Out;
    OutRejected = 0;
    for (int32 T = 0; T < Targets.Num(); ++T)
    {
        const double Fit = Targets[T].Value / FMath::Sin(HalfV);
        for (const double Factor : Distances)
        {
            for (const double Elevation : Elevations)
            {
                for (int32 H = 0; H < Headings; ++H)
                {
                    const double Yaw = 2.0 * PI * H / Headings, Rise = FMath::DegreesToRadians(Elevation);
                    const FVector Away(FMath::Cos(Rise) * FMath::Cos(Yaw), FMath::Cos(Rise) * FMath::Sin(Yaw), FMath::Sin(Rise));
                    FCandidate View;
                    View.Location = Targets[T].Key + Away * (Fit * Factor);
                    View.Rotation = (-Away).Rotation();
                    View.Target = T;
                    bool bClear = !World.OverlapAnyTestByChannel(View.Location, FQuat::Identity, ECC_Camera, FCollisionShape::MakeSphere(Clearance), Open);
                    for (const FSubject& Subject : Subjects)
                    {
                        bClear &= Subject.Box.ComputeSquaredDistanceToPoint(View.Location) >= Clearance * Clearance;
                    }
                    if (bClear)
                    {
                        Out.Add(View);
                    }
                    else
                    {
                        ++OutRejected;
                    }
                }
            }
        }
    }
    return Out;
}

McpLook::FView ViewOf(const FCandidate& Candidate, double Fov, const FIntPoint& Size)
{
    McpLook::FView View;
    View.Location = Candidate.Location;
    View.Rotation = Candidate.Rotation;
    View.Fov = static_cast<float>(Fov);
    View.Size = Size;
    View.Source = McpLook::ESource::Ldr;
    return View;
}

TArray<FString> ImagesIn(const FString& Folder)
{
    TArray<FString> Names;
    IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*")), true, false);
    TArray<FString> Out;
    for (const FString& Name : Names)
    {
        const FString Extension = FPaths::GetExtension(Name).ToLower();
        if (Extension == TEXT("png") || Extension == TEXT("jpg") || Extension == TEXT("jpeg") || Extension == TEXT("bmp") || Extension == TEXT("exr"))
        {
            Out.Add(Folder / Name);
        }
    }
    Out.Sort();
    return Out;
}

// A project folder a payload names (outputDir/folder), else Default under Saved; false with OutError when unsafe.
bool ResolveFolder(const FString& Asked, const FString& Default, FString& OutFolder, FString& OutError)
{
    if (Asked.IsEmpty())
    {
        OutFolder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Default);
        return true;
    }
    FString Safe;
    return McpResolveProjectFilePath(Asked, OutFolder, Safe, OutError);
}
} // namespace

bool HandleCompile(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                   TSharedPtr<FMcpBridgeWebSocket> Socket)
{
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
    const int32 Count = GetJsonIntField(Payload, TEXT("count"), 5);
    const int32 Width = GetJsonIntField(Payload, TEXT("width"), 1920), Height = GetJsonIntField(Payload, TEXT("height"), 1080);
    const double Fov = GetJsonNumberField(Payload, TEXT("fov"), 60.0);
    const double Clearance = GetJsonNumberField(Payload, TEXT("clearanceCm"), 30.0);
    const int32 PreviewWidth = GetJsonIntField(Payload, TEXT("previewWidth"), 128);
    const bool bDryRun = GetJsonBoolField(Payload, TEXT("dryRun"), false);
    FProblem Problem;
    Problem.Count = Count;
    Problem.Diversity = GetJsonNumberField(Payload, TEXT("diversity"), Problem.Diversity);
    Problem.Quality = PreviewWidth > 0 ? GetJsonNumberField(Payload, TEXT("quality"), Problem.Quality) : 0.0;
    if (Count < 1 || Count > MaxShots || Width < 320 || Width > 3840 || Height < 180 || Height > 2160 || Width % 8 || Height % 8 ||
        Fov < 10.0 || Fov > 120.0 || Clearance < 0.0 || Clearance > 500.0 || Problem.Diversity < 0.0 || Problem.Diversity > 10.0 ||
        Problem.Quality < 0.0 || Problem.Quality > 10.0 || (PreviewWidth != 0 && (PreviewWidth < 64 || PreviewWidth > 512)))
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
    TArray<FString> Earlier;
    for (const FString& File : ImagesIn(Folder))
    {
        if (FPaths::GetBaseFilename(File).StartsWith(Name + TEXT("_")))
        {
            Earlier.Add(File);
        }
    }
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
    // Likeness of views: direction and place.
    FBox Scene(ForceInit);
    for (const FSubject& Subject : Subjects)
    {
        Scene += Subject.Box;
    }
    const double PlaceScale = FMath::Max(1.0, SimilarPlace * Scene.GetExtent().Size() * 3.0);
    const double TurnScale = FMath::DegreesToRadians(SimilarTurn);
    if (Problem.Diversity > 0.0)
    {
        Problem.Similarity.SetNum(Views.Num());
        for (int32 V = 0; V < Views.Num(); ++V)
        {
            Problem.Similarity[V].SetNumUninitialized(Views.Num());
            const FVector Dir = Views[V].Rotation.Vector();
            for (int32 U = 0; U < Views.Num(); ++U)
            {
                const double Turn = FMath::Acos(FMath::Clamp(FVector::DotProduct(Dir, Views[U].Rotation.Vector()), -1.0, 1.0)) / TurnScale;
                const double Place = FVector::Dist(Views[V].Location, Views[U].Location) / PlaceScale;
                Problem.Similarity[V][U] = FMath::Exp(-0.5 * (Turn * Turn + Place * Place));
            }
        }
    }
    const FIntPoint Preview(PreviewWidth, FMath::Max(8, FMath::RoundToInt(PreviewWidth * double(Height) / Width / 8.0) * 8));
    TMap<int32, McpStoreShots::FExposure> Previews;
    // One small camera, moved to each view the lazy queue brings to the top: a cut each time, so eye adaptation snaps to
    // the view as a shot's first frame would, without a capture made and torn down for every frame graded.
    TUniquePtr<McpLook::FFrameCamera> Previewer;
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
            const FExposure Exposure = ExposureOf(Previewer->Draw(SCS_FinalColorLDR, 1));
            Previews.Add(V, Exposure);
            return Exposure.Grade;
        };
    }
    const FSelection Selection = Select(Problem);
    Previewer.Reset();

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("name"), Name);
    TArray<TSharedPtr<FJsonValue>> Shots, Files;
    TArray<FString> Written;
    const FIntPoint Size(Width, Height);
    if (!bDryRun)
    {
        IFileManager::Get().MakeDirectory(*Folder, true);
        for (const FString& File : Earlier)
        {
            IFileManager::Get().Delete(*File);
        }
    }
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
            if (Settled.Pixels.Num() == 0 ||
                !McpLook::WriteCapture(Folder / FString::Printf(TEXT("%s_%02d"), *Name, K + 1), Settled.Pixels, Size, McpLook::ESource::Ldr, Path, Error))
            {
                Bridge.SendAutomationError(Socket, RequestId, Settled.Pixels.Num() == 0 ? FString(TEXT("A shot's capture came back empty.")) : Error,
                                           TEXT("CAPTURE_FAILED"));
                return true;
            }
            Shot->SetStringField(TEXT("file"), Path);
            Shot->SetBoolField(TEXT("settled"), Settled.bSettled);
            Written.Add(Path);
            Files.Add(MakeShared<FJsonValueString>(Path));
        }
        Shots.Add(MakeShared<FJsonValueObject>(Shot));
    }
    Result->SetArrayField(TEXT("shots"), Shots);
    TArray<TSharedPtr<FJsonValue>> Covered;
    for (int32 I = 0; I < Subjects.Num(); ++I)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("subject"), Subjects[I].Label);
        Row->SetNumberField(TEXT("weight"), Subjects[I].Weight);
        Row->SetNumberField(TEXT("covered"), Rounded(Selection.Covered.IsValidIndex(I) ? Selection.Covered[I] : 0.0));
        Covered.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("subjects"), Covered);
    TSharedPtr<FJsonObject> Solver = MakeShared<FJsonObject>();
    Solver->SetStringField(TEXT("method"), TEXT("lazy greedy over a monotone submodular objective (probabilistic coverage + facility location + modular grade)"));
    Solver->SetNumberField(TEXT("value"), Rounded(Selection.Value));
    Solver->SetNumberField(TEXT("bound"), Rounded(Selection.Bound));
    Solver->SetNumberField(TEXT("certifiedRatio"), Rounded(Selection.Certified));
    Solver->SetNumberField(TEXT("guarantee"), Rounded(1.0 - FMath::Exp(-1.0)));
    Solver->SetNumberField(TEXT("candidates"), Views.Num());
    Solver->SetNumberField(TEXT("rejected"), Rejected + (All.Num() - Views.Num()));
    Solver->SetNumberField(TEXT("evaluations"), Selection.Evaluations);
    Solver->SetNumberField(TEXT("graded"), Selection.Graded);
    Solver->SetNumberField(TEXT("diversity"), Problem.Diversity);
    Solver->SetNumberField(TEXT("quality"), Problem.Quality);
    Result->SetObjectField(TEXT("solver"), Solver);
    Result->SetNumberField(TEXT("width"), Width);
    Result->SetNumberField(TEXT("height"), Height);
    Result->SetBoolField(TEXT("dryRun"), bDryRun);
    int32 Findings = 0;
    if (!bDryRun)
    {
        Result->SetStringField(TEXT("outputDir"), Folder);
        Result->SetArrayField(TEXT("files"), Files);
        // The manifest: every shot's pose, so the set can be drawn again after the level changes.
        TSharedPtr<FJsonObject> Manifest = MakeShared<FJsonObject>();
        Manifest->SetStringField(TEXT("name"), Name);
        Manifest->SetStringField(TEXT("level"), World->GetOutermost()->GetName());
        Manifest->SetNumberField(TEXT("width"), Width);
        Manifest->SetNumberField(TEXT("height"), Height);
        Manifest->SetArrayField(TEXT("shots"), Shots);
        FString Text;
        const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
        FJsonSerializer::Serialize(Manifest.ToSharedRef(), Writer);
        const FString ManifestPath = Folder / (Name + TEXT(".json"));
        FFileHelper::SaveStringToFile(Text, *ManifestPath);
        Result->SetStringField(TEXT("manifest"), ManifestPath);
        Result->SetObjectField(TEXT("audit"), AuditFiles(Written, Spec, Findings));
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

bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    FString Error;
    TArray<FString> Files;
    const TArray<FString> Named = McpHandlerUtils::GetStringArrayField(Payload, TEXT("files"));
    const FString Asked = GetJsonStringField(Payload, TEXT("folder"));
    if (Named.Num() > 0 && !Asked.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Give folder or files, not both."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Named.Num() == 0 && Asked.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("Give the folder the shots are in, or the files."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    for (const FString& Name : Named)
    {
        FString Path, Safe;
        if (!McpResolveProjectFilePath(Name, Path, Safe, Error))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
            return true;
        }
        if (!IFileManager::Get().FileExists(*Path))
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s is not there."), *Name), TEXT("FILES_NOT_FOUND"));
            return true;
        }
        Files.Add(Path);
    }
    if (!Asked.IsEmpty())
    {
        FString Folder, Safe;
        if (!McpResolveProjectFilePath(Asked, Folder, Safe, Error))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("SECURITY_VIOLATION"));
            return true;
        }
        Files = ImagesIn(Folder);
        if (!IFileManager::Get().DirectoryExists(*Folder) || Files.Num() == 0)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No images in %s."), *Asked), TEXT("FILES_NOT_FOUND"));
            return true;
        }
    }
    FSpec Spec;
    if (!ReadSpec(Payload, Spec, Error))
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    int32 Findings = 0;
    TSharedPtr<FJsonObject> Result = AuditFiles(Files, Spec, Findings);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true,
                                  Findings == 0 ? FString::Printf(TEXT("%d images meet the store spec."), Files.Num())
                                                : FString::Printf(TEXT("%d images break the store spec %d times."), Files.Num(), Findings),
                                  Result);
    return true;
}
} // namespace McpStoreShots
