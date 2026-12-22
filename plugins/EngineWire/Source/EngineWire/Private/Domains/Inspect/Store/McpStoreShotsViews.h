// Copyright (c) 2025 EngineWire Contributors
// compile_store_shots' views (McpStoreShots.h): the subjects a request names, the candidate views round them, what each
// view shows of each subject, and the folders and files it reads and writes (McpStoreShotsViews.cpp). In a named
// namespace, as the files of a unity build share one.
#pragma once

#include "CollisionQueryParams.h"
#include "CoreMinimal.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Store/McpStoreShots.h"
#include "Dom/JsonObject.h"

class AActor;
class UWorld;

namespace McpStoreShots::Views
{
inline constexpr int32 MaxSubjects = 32;
inline constexpr int32 MaxShots = 20;
inline constexpr double Distances[] = {1.3, 2.1, 3.4};      // times the distance that just fits the target in the frame's height
inline constexpr double Elevations[] = {6.0, 20.0, 38.0};   // degrees above the target's centre
inline constexpr int32 Headings = 12;                   // round the target
inline constexpr double SimilarTurn = 30.0;             // degrees between view directions at which two views are e^-1/2 alike
inline constexpr double SimilarPlace = 0.35;            // the same for places, as a share of the scene's radius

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

bool ProjectTo(const FVector& Point, const FVector& Camera, const FRotator& Rotation, const FLensModel& Lens, FVector2D& Out);
// The share of nine sight lines across Subject (as the camera sees it) that reach it with nothing in between.
double ClearShare(UWorld& World, const FSubject& Subject, const FVector& Camera);
// The share of the frame that something other than Subject fills close to the camera.
double Obstructed(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double Distance);
// q: how well a view shows a subject (zero out of frame); OutSize its height as a share of the frame's.
double Shows(UWorld& World, const FSubject& Subject, const FCandidate& View, const FLensModel& Lens, double& OutSize);
double Rounded(double V, double Step = 10000.0);
// The subjects a payload names (subjects, each weighted by weights in order, default 1), and every actor with tag.
bool ReadSubjects(UWorld& World, const TSharedPtr<FJsonObject>& Payload, TArray<FSubject>& Out, TArray<FString>& OutMissing, FString& OutError);
// Rings of views round each subject and round the group, kept where a sphere of Clearance is clear of everything.
TArray<FCandidate> Candidates(UWorld& World, const TArray<FSubject>& Subjects, const FLensModel& Lens, double Clearance, int32& OutRejected);
McpLook::FView ViewOf(const FCandidate& Candidate, double Fov, const FIntPoint& Size);
TArray<FString> ImagesIn(const FString& Folder);
// The most images one audit reads (files takes as many): each is decoded and held, and every pair is compared.
inline constexpr int32 MaxAuditImages = 100;
// Whether File is one of set Name's shots, <Name>_<shot number> and nothing more: a set named Arena does not take the
// shots of Arena_Store, drawn into the same folder, for its own (McpStoreShotsReport.cpp).
bool IsShotOf(const FString& File, const FString& Name);
// A project folder a payload names (outputDir/folder), else Default under Saved; false with OutError when unsafe.
bool ResolveFolder(const FString& Asked, const FString& Default, FString& OutFolder, FString& OutError);
// How alike every two views are, by direction and by place (McpStoreShotsReport.cpp).
TArray<TArray<double>> Likeness(const TArray<FSubject>& Subjects, const TArray<FCandidate>& Views);
TArray<TSharedPtr<FJsonValue>> CoveredRows(const TArray<FSubject>& Subjects, const FSelection& Selection);
TSharedPtr<FJsonObject> SolverReport(const FSelection& Selection, const FProblem& Problem, int32 Candidates, int32 Rejected);
// Writes the manifest in Folder, at OutPath: false when it could not be written (OutError says why), and a write that
// failed part way may have left a file at OutPath.
bool WriteManifest(const FString& Folder, const FString& Name, const FString& Level, const FIntPoint& Size, const TArray<TSharedPtr<FJsonValue>>& Shots,
                   FString& OutPath, FString& OutError);
// A set drawn again is drawn into <Folder>/<Name>.mcpnew, beside the set it replaces, and put in place only once every
// file is written: a capture or write that fails leaves the earlier set as it was (McpStoreShotsReport.cpp).
FString StagingFolder(const FString& Folder, const FString& Name);
// Deletes the staged files (an empty entry is skipped, and so is a file with a link on its way), and then the staging
// folder when nothing else is left in it.
void Unstage(const FString& Staging, const TArray<FString>& Staged);
// Moves Staged into Folder in place of Earlier and the earlier manifest, each kept as <file>.mcpold until the new set
// is in: on a failed move the new files go and the earlier ones come back, false with OutError. Unstages either way.
bool PutInPlace(const FString& Folder, const FString& Name, const TArray<FString>& Earlier, const TArray<FString>& Staged, FString& OutError);
} // namespace McpStoreShots::Views
