// Copyright (c) 2025 EngineWire Contributors
//
// compile_coverage run again (McpCoverageWrite.h): the cameras an earlier run left on the sequence are found, and go in
// the new run's step, and a camera name another actor already answers to, or a current level the caller may not change,
// refuses the run before anything changes.
#include "Domains/Sequence/Coverage/McpCoverageWrite.h"

#include "CineCameraActor.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "LevelSequence.h"
#include "MovieScene.h"

namespace McpCoverage::CoverageReplace
{
namespace
{
// The number N of a label <Prefix>_N, else 0.
int32 CameraNumber(const FString& Label, const FString& Prefix)
{
    const FString Number = Label.StartsWith(Prefix + TEXT("_")) ? Label.RightChop(Prefix.Len() + 1) : FString();
    bool bDigits = !Number.IsEmpty() && Number.Len() < 9;
    for (const TCHAR Char : Number)
    {
        bDigits &= FChar::IsDigit(Char);
    }
    return bDigits ? FCString::Atoi(*Number) : 0;
}
} // namespace

FName CameraOwner(const ULevelSequence& Sequence, const AActor& Camera)
{
    return FName(*(TEXT("EngineWire.Coverage.") + Sequence.GetPathName() + TEXT(".") + Camera.GetActorGuid().ToString()));
}

TArray<AActor*> Earlier(ULevelSequence& Sequence, UWorld& World, const FString& Prefix)
{
    TArray<AActor*> Out;
    for (TActorIterator<ACineCameraActor> It(&World); It; ++It)
    {
        if (CameraNumber(It->GetActorLabel(), Prefix) > 0 && It->Tags.Contains(CameraOwner(Sequence, **It)) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) &&
            McpSequenceCinematics::FindExistingBinding(&Sequence, *It, &World).IsValid())
        {
            Out.Add(*It);
        }
    }
    return Out;
}

FString NameTaken(UWorld& World, const FString& Prefix, int32 Needed, const TArray<AActor*>& Replaced)
{
    for (int32 Number = 1; Number <= Needed; ++Number)
    {
        const FString Label = FString::Printf(TEXT("%s_%d"), *Prefix, Number);
        AActor* Taken = McpActorAnsweringTo(&World, Label);
        if (Taken && !Replaced.Contains(Taken))
        {
            return McpActorNameTakenMessage(Label, *Taken) +
                   TEXT(" (the cameras are named cameraPrefix_1 on, so give another cameraPrefix); nothing changed.");
        }
    }
    return FString();
}

bool MaySpawnCamera(const UWorld& World)
{
    // SpawnActorInActiveWorld places an actor in the editor world's current level when Play is not running.
    return McpCapabilityPrincipal::ActiveRequestPermitsObject(World.GetCurrentLevel());
}

bool Retire(ULevelSequence& Sequence, UMovieScene& MovieScene, AActor& Camera)
{
    const FGuid Binding = McpSequenceCinematics::FindExistingBinding(&Sequence, &Camera, Camera.GetWorld());
    TArray<FGuid> Gone = {Binding};
    for (int32 Index = 0; Index < MovieScene.GetPossessableCount(); ++Index)
    {
        if (MovieScene.GetPossessable(Index).GetParent() == Binding)
        {
            Gone.Add(MovieScene.GetPossessable(Index).GetGuid());
        }
    }
    for (int32 Index = Gone.Num() - 1; Index >= 0; --Index)
    {
        Sequence.UnbindPossessableObjects(Gone[Index]);
        if (!MovieScene.RemovePossessable(Gone[Index])) return false;
    }
    return Camera.GetWorld()->EditorDestroyActor(&Camera, true);
}
} // namespace McpCoverage::CoverageReplace

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PreviewScene.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveCameraOwnership, "EngineWire.Preservation.CameraOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveCameraOwnership::RunTest(const FString&)
{
    using namespace McpCoverage::CoverageReplace;
    FPreviewScene Preview;
    UWorld* World = Preview.GetWorld();
    ACineCameraActor* Camera = World->SpawnActor<ACineCameraActor>();
    if (!TestNotNull(TEXT("camera"), Camera)) return false;
    Camera->SetActorLabel(TEXT("Audit_1"));
    ULevelSequence* Sequence = NewObject<ULevelSequence>();
    Sequence->Initialize();
    const FGuid Binding = McpSequenceCinematics::ResolveOrCreateBinding(Sequence, Camera);
    TestTrue(TEXT("camera bound"), Binding.IsValid());
    TestTrue(TEXT("numbered manual camera protected"), Earlier(*Sequence, *World, TEXT("Audit")).IsEmpty());
    Camera->Tags.Add(CameraOwner(*Sequence, *Camera));
    TestTrue(TEXT("generated binding recognized"), Earlier(*Sequence, *World, TEXT("Audit")).Contains(Camera));
    return true;
}
#endif
