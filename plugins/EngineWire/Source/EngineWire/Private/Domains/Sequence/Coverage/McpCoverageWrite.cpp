// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage's write and proof (McpCoverageWrite.h).
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"

#include "Camera/CameraComponent.h"
#include "CineCameraActor.h"
#include "Domains/Sequence/Metadata/McpSequenceOwnership.h"
#include "CineCameraComponent.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Foundation/BridgeHelpers/Actors/McpActorMove.h"
#include "Foundation/BridgeHelpers/Actors/McpActorSpawnHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "Tracks/MovieSceneCameraCutTrack.h"

namespace McpCoverage
{
namespace CoverageWrite
{
// A camera as written: where it stands and the frame its lens gives.
FSetup AsWritten(const FSetup& Planned, AActor& Camera)
{
    FSetup Out = Planned;
    Out.Camera = Camera.GetActorTransform();
    if (UCameraComponent* Component = Camera.FindComponentByClass<UCameraComponent>())
    {
        FMinimalViewInfo View;
        Component->GetCameraView(0.f, View);
        Out.Lens.TanHalfH = FMath::Tan(FMath::DegreesToRadians(static_cast<double>(View.FOV)) / 2.0);
        Out.Lens.TanHalfV = Out.Lens.TanHalfH / FMath::Max(static_cast<double>(View.AspectRatio), 0.1);
        Out.Camera = FTransform(View.Rotation, View.Location);
    }
    return Out;
}
} // namespace CoverageWrite

TArray<FRun> RunsOf(const TArray<FBeat>& Beats, const FCoverPlan& Plan)
{
    TArray<FRun> Runs;
    for (int32 B = 0; B < Beats.Num(); ++B)
    {
        if (Runs.Num() > 0 && Runs.Last().Setup == Plan.Setup[B])
        {
            Runs.Last().Last = B;
            Runs.Last().End = Beats[B].End;
            continue;
        }
        if (Runs.Num() > 0)
        {
            Runs.Last().End = Beats[B].Start; // a cut holds its shot up to the next one
        }
        Runs.Add({Plan.Setup[B], B, B, Beats[B].Start, Beats[B].End});
    }
    return Runs;
}

bool WriteCoverage(ULevelSequence& Sequence, const TArray<FSetup>& Setups, const TArray<FRun>& Runs, const FCoverPlan& Plan,
                   const FString& Prefix, TMap<int32, AActor*>& OutCameras, const TSharedPtr<FJsonObject>& Result, FString& OutCode,
                   FString& OutError)
{
    using namespace CoverageReplace;
    UMovieScene* MovieScene = Sequence.GetMovieScene();
    UMovieSceneCameraCutTrack* Cuts = McpSequenceCinematics::CameraCutTrack(*MovieScene);
    UWorld* World = McpHandlerUtils::GetEditorWorld(); // the handler refused already without one
    const TArray<AActor*> Replaced = World ? Earlier(Sequence, *World, Prefix) : TArray<AActor*>();
    OutError = World ? NameTaken(*World, Prefix, Plan.Used.Num(), Replaced) : FString();
    if (!OutError.IsEmpty())
    {
        OutCode = TEXT("ACTOR_NAME_TAKEN");
        return false;
    }
    const FName Owner(TEXT("EngineWire.Coverage"));
    if (Cuts) for (UMovieSceneSection* Section : Cuts->GetAllSections()) {
        if (!Section || McpSequenceOwnership::Get(Section, Owner) != Prefix + TEXT(":") + Section->GetPathName()) {
            OutCode = TEXT("CUT_TRACK_IN_USE"); OutError = TEXT("The sequence has cuts not made by this coverage run."); return false;
        }
    }
    TArray<UObject*> Touched = {&Sequence, MovieScene};
    Touched.Append(Replaced);
    if (Cuts)
    {
        Touched.Add(Cuts);
    }
    FMcpScopedEditorTransaction Transaction(NSLOCTEXT("McpCoverage", "Coverage", "Compile Coverage"), EMcpMutationDurability::EditorStateOnly, Touched);
    if (!Transaction.IsRecordingUndo()) // coverage is written only as an undo step
    {
        OutCode = Transaction.GetRefusalCode();
        OutError = Transaction.GetRefusalDetail();
        return false;
    }
    // A run again takes the earlier run's place: its cameras and their bindings go, so none stacks beside the new ones.
    TArray<FString> ReplacedLabels;
    for (AActor* Camera : Replaced)
    {
        ReplacedLabels.Add(Camera->GetActorLabel());
        if (!Retire(Sequence, *MovieScene, *Camera)) {
            Transaction.TakeBack(); OutCode = TEXT("REPLACE_FAILED"); OutError = TEXT("Camera retirement failed; check the level after rollback."); return false;
        }
    }
    for (int32 I = 0; I < Plan.Used.Num(); ++I)
    {
        const FSetup& Setup = Setups[Plan.Used[I]];
        const FString Label = FString::Printf(TEXT("%s_%d"), *Prefix, I + 1);
        ACineCameraActor* Camera = SpawnActorInActiveWorld<ACineCameraActor>(ACineCameraActor::StaticClass(), Setup.Camera.GetLocation(), Setup.Camera.Rotator(), Label);
        UCineCameraComponent* Cine = Camera ? Camera->GetCineCameraComponent() : nullptr;
        if (!Cine)
        {
            Transaction.TakeBack(); // the cameras spawned before it, and the earlier ones, as they were
            OutCode = TEXT("SPAWN_FAILED");
            OutError = FString::Printf(TEXT("The camera %s could not be spawned; nothing changed."), *Label);
            return false;
        }
        Camera->Tags.AddUnique(CameraOwner(Sequence, *Camera));
        Cine->SetCurrentFocalLength(static_cast<float>(Setup.FocalLength));
        Cine->FocusSettings.FocusMethod = ECameraFocusMethod::Manual;
        Cine->FocusSettings.ManualFocusDistance = static_cast<float>(Setup.FocusDistance);
        McpFinishEditorMove(Camera);
        Camera->MarkPackageDirty();
        OutCameras.Add(Plan.Used[I], Camera);
    }
    Cuts = Cuts ? Cuts : Cast<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
    if (!Cuts)
    {
        Transaction.TakeBack();
        OutCode = TEXT("CUT_TRACK_FAILED");
        OutError = TEXT("The sequence would not take a camera cut track; nothing changed.");
        return false;
    }
    const TArray<UMovieSceneSection*> Old = Cuts->GetAllSections(); // the coverage owns the cuts
    for (UMovieSceneSection* Section : Old)
    {
        Cuts->RemoveSection(*Section);
    }
    for (const FRun& Run : Runs)
    {
        const FGuid Binding = McpSequenceCinematics::ResolveOrCreateBinding(&Sequence, OutCameras[Run.Setup]);
        UMovieSceneCameraCutSection* Cut = Binding.IsValid()
            ? Cuts->AddNewCameraCut(FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Binding)), Run.Start)
            : nullptr;
        if (!Cut)
        {
            Transaction.TakeBack(); // the old cuts back, the cameras gone
            OutCode = TEXT("CUT_TRACK_FAILED");
            OutError = TEXT("A camera cut could not be added; nothing changed.");
            return false;
        }
        Cut->SetRange(TRange<FFrameNumber>(Run.Start, Run.End));
        McpSequenceOwnership::Put(Cut, Owner, Prefix + TEXT(":") + Cut->GetPathName());
    }
    MovieScene->Modify();
    Sequence.MarkPackageDirty();
    if (ReplacedLabels.Num() > 0)
    {
        Result->SetArrayField(TEXT("replacedCameras"), McpHandlerUtils::ToJsonStringArray(ReplacedLabels));
    }
    Transaction.DescribeInto(Result);
    return true;
}

bool Prove(const FScene& Scene, const TArray<FBeat>& Beats, const TArray<FSetup>& Setups, const TArray<FRun>& Runs,
           const TMap<int32, AActor*>* Cameras, const FFrameRate& Display, const TSharedPtr<FJsonObject>& Result)
{
    using namespace CoverageWrite;
    const auto Judged = [&](int32 K) { return Cameras && Cameras->Contains(K) ? AsWritten(Setups[K], *(*Cameras)[K]) : Setups[K]; };
    int32 Covered = 0;
    TArray<TSharedPtr<FJsonValue>> Shots;
    for (const FRun& Run : Runs)
    {
        const FSetup Shot = Judged(Run.Setup);
        for (int32 B = Run.First; B <= Run.Last; ++B)
        {
            FCover Cover;
            FString Why;
            const bool bCovered = CoverOf(Scene, Shot, B, Beats[B], Cover, &Why);
            Covered += bCovered ? 1 : 0;
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("beat"), B);
            Row->SetBoolField(TEXT("covered"), bCovered);
            if (!bCovered)
            {
                Row->SetStringField(TEXT("why"), Why);
            }
            Shots.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    TArray<McpSeqAudit::FCutView> Views;
    for (int32 I = 1; I < Runs.Num(); ++I)
    {
        const FSetup From = Judged(Runs[I - 1].Setup), To = Judged(Runs[I].Setup);
        Views.Add(CutView(Scene, From.Camera, From.HorizontalFov(), To.Camera, To.HorizontalFov(), Runs[I].Start));
    }
    FString RuleError;
    const TArray<McpSeqAudit::FCutJudgement> Judgements = McpSeqAudit::JudgeCuts(Views, &RuleError);
    int32 Jumps = 0, Crossings = 0, Flips = 0;
    TArray<TSharedPtr<FJsonValue>> CutRows;
    for (int32 I = 0; I < Judgements.Num(); ++I)
    {
        const McpSeqAudit::FCutJudgement& J = Judgements[I];
        Jumps += J.bJump ? 1 : 0;
        Crossings += J.bCrossed ? 1 : 0;
        Flips += J.bDirectionFlipped ? 1 : 0;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("frame"), McpAutoEdit::ShownFrom(Runs[I + 1].Start, Scene.Ticks, Display)); // the new shot's first frame
        Row->SetNumberField(TEXT("angleDegrees"), FMath::RoundToDouble(J.AngleDegrees * 10.0) / 10.0);
        Row->SetNumberField(TEXT("sizeRatio"), FMath::RoundToDouble(J.SizeRatio * 1000.0) / 1000.0);
        Row->SetBoolField(TEXT("jump"), J.bJump);
        Row->SetBoolField(TEXT("crossed"), J.bCrossed);
        Row->SetBoolField(TEXT("flipped"), J.bDirectionFlipped);
        CutRows.Add(MakeShared<FJsonValueObject>(Row));
    }
    const bool bPass = RuleError.IsEmpty() && Covered == Beats.Num() && Jumps + Crossings + Flips == 0;
    const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
    Proof->SetBoolField(TEXT("asWritten"), Cameras != nullptr);
    Proof->SetNumberField(TEXT("beatsCovered"), Covered);
    Proof->SetNumberField(TEXT("beats"), Beats.Num());
    Proof->SetArrayField(TEXT("shots"), Shots);
    Proof->SetArrayField(TEXT("cuts"), CutRows);
    Proof->SetNumberField(TEXT("jumps"), Jumps);
    Proof->SetNumberField(TEXT("crossings"), Crossings);
    Proof->SetNumberField(TEXT("flips"), Flips);
    if (!RuleError.IsEmpty())
    {
        Proof->SetStringField(TEXT("ruleError"), RuleError);
    }
    Result->SetObjectField(TEXT("proof"), Proof);
    Result->SetStringField(TEXT("verdict"), bPass ? TEXT("pass") : TEXT("fail"));
    return bPass;
}
} // namespace McpCoverage
