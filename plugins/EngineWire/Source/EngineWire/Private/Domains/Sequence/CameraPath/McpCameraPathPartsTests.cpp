// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/CameraPath/McpCameraPathParts.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Domains/Sequence/Audit/McpSeqAuditReadback.h"
#include "Domains/Sequence/CameraPath/McpCameraPathRequest.h"
#include "Domains/Sequence/CameraPath/McpCameraPathScene.h"
#include "Domains/Sequence/Cinematics/McpSeqCine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneFloatSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpCameraPathPartsTest, "EngineWire.Sequence.CameraPathParts",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPlayedFocalLengthTest, "EngineWire.Sequence.PlayedFocalLength",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr int32 PartsTestTicks = 24000;

UWorld* PartsTestWorld(const TCHAR* Name)
{
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), Name), nullptr, true);
    if (World)
    {
        World->GetOutermost()->SetFlags(RF_Transient);
    }
    return World;
}

ULevelSequence* PartsTestSequence()
{
    ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage());
    Sequence->Initialize();
    Sequence->GetMovieScene()->SetPlaybackRange(FFrameNumber(0), PartsTestTicks);
    return Sequence;
}

FGuid PartsTestBind(ULevelSequence& Sequence, AActor& Actor, UActorComponent& Part)
{
    McpSequenceCinematics::FNewBinding New;
    const FGuid Parent = McpSequenceCinematics::BindActor(&Sequence, &Actor, New);
    New.Keep();
    return McpSequenceCinematics::BindComponentUnderActor(&Sequence, Parent, &Part, &Actor);
}

AStaticMeshActor* PartsTestCube(UWorld& World, const FVector& At)
{
    AStaticMeshActor* Actor = World.SpawnActor<AStaticMeshActor>(At, FRotator::ZeroRotator);
    if (Actor)
    {
        Actor->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
    }
    return Actor;
}
} // namespace

// An actor standing 50 m from the path, a part of which the sequence takes onto it from its middle on: the part is found
// at the frames it plays there and not before, with what hangs on it, and one the sequence takes elsewhere is not.
bool FMcpCameraPathPartsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = PartsTestWorld(TEXT("PartsTest"));
    if (!TestNotNull(TEXT("a world of its own"), World))
    {
        return false;
    }
    ULevelSequence* Sequence = PartsTestSequence();
    AStaticMeshActor* Crane = PartsTestCube(*World, FVector(5000.0, 0.0, 0.0));
    AStaticMeshActor* Load = PartsTestCube(*World, FVector(5000.0, 0.0, 300.0));
    if (!TestTrue(TEXT("two actors"), Crane && Load))
    {
        World->DestroyWorld(false);
        return false;
    }
    UStaticMeshComponent* Arm = NewObject<UStaticMeshComponent>(Crane, TEXT("Arm"));
    Arm->SetStaticMesh(Crane->GetStaticMeshComponent()->GetStaticMesh());
    Arm->SetupAttachment(Crane->GetRootComponent());
    Crane->AddInstanceComponent(Arm);
    Arm->RegisterComponent();
    Load->AttachToComponent(Arm, FAttachmentTransformRules::KeepWorldTransform);

    UMovieScene3DTransformTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieScene3DTransformTrack>(PartsTestBind(*Sequence, *Crane, *Arm));
    UMovieScene3DTransformSection* Section = Track ? Cast<UMovieScene3DTransformSection>(Track->CreateNewSection()) : nullptr;
    if (!TestNotNull(TEXT("the arm's transform track"), Section))
    {
        World->DestroyWorld(false);
        return false;
    }
    Section->SetRange(TRange<FFrameNumber>(FFrameNumber(PartsTestTicks / 2), FFrameNumber(PartsTestTicks)));
    Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>()[0]->SetDefault(-5000.0); // on the crane, so at the origin
    Track->AddSection(*Section);

    const McpCameraPath::FPlayedParts Played(*Sequence, *World);
    TestTrue(TEXT("the crane and its load are changed in a way the check does not play"), Played.Changed().Contains(Crane) && Played.Changed().Contains(Load));
    const FBox Path = FBox::BuildAABB(FVector::ZeroVector, FVector(200.0));
    const FFrameTime First(0), Before(PartsTestTicks / 2 - 1000), Last(PartsTestTicks - 1000);
    TestFalse(TEXT("where it stands it is clear of the path"), Played.ComesNear(*Crane, Path, First, Before, true));
    TestTrue(TEXT("the arm the sequence takes onto the path is found"), Played.ComesNear(*Crane, Path, First, Last, true));
    TestFalse(TEXT("the load is carried over the path, clear of it"), Played.ComesNear(*Load, Path, First, Last, true));
    const FBox High = FBox::BuildAABB(FVector(0.0, 0.0, 300.0), FVector(100.0));
    TestTrue(TEXT("and is found where the arm takes it"), Played.ComesNear(*Load, High, First, Last, true));
    const FBox Elsewhere = FBox::BuildAABB(FVector(0.0, 5000.0, 0.0), FVector(200.0));
    TestFalse(TEXT("nothing plays elsewhere"), Played.ComesNear(*Crane, Elsewhere, First, Last, true));
    World->DestroyWorld(false);
    return true;
}

// A focal length keyed at zero, which the lens plays at its shortest: the camera path and the render readback read it so.
bool FMcpPlayedFocalLengthTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = PartsTestWorld(TEXT("FocalTest"));
    if (!TestNotNull(TEXT("a world of its own"), World))
    {
        return false;
    }
    ULevelSequence* Sequence = PartsTestSequence();
    ACineCameraActor* Camera = World->SpawnActor<ACineCameraActor>();
    UCineCameraComponent* Lens = Camera ? Camera->GetCineCameraComponent() : nullptr;
    if (!TestNotNull(TEXT("a cine camera"), Lens))
    {
        World->DestroyWorld(false);
        return false;
    }
    Lens->LensSettings.MinFocalLength = 20.f;
    Lens->LensSettings.MaxFocalLength = 100.f;
    Lens->SetCurrentFocalLength(50.f);
    const double Longer = Lens->GetHorizontalFieldOfView();
    const FName Property = GET_MEMBER_NAME_CHECKED(UCineCameraComponent, CurrentFocalLength);
    UMovieSceneFloatTrack* Track = Sequence->GetMovieScene()->AddTrack<UMovieSceneFloatTrack>(PartsTestBind(*Sequence, *Camera, *Lens));
    UMovieSceneSection* Section = Track ? Track->CreateNewSection() : nullptr;
    if (!TestNotNull(TEXT("the focal length track"), Section))
    {
        World->DestroyWorld(false);
        return false;
    }
    Track->SetPropertyNameAndPath(Property, Property.ToString());
    Section->SetRange(TRange<FFrameNumber>::All());
    Track->AddSection(*Section);
    for (const float Keyed : {0.f, -5.f, 12.f})
    {
        Section->GetChannelProxy().GetChannel<FMovieSceneFloatChannel>(0)->SetDefault(Keyed);
        const double Tan = McpCameraPath::Request::LensAt(*Sequence, *Camera, FFrameTime(0)).TanHalfH;
        const double Fov = McpSeqAudit::Readback::LensViewAt(*Sequence, *Camera, FFrameTime(0)).Fov;
        Lens->SetCurrentFocalLength(Keyed); // as playback sets it
        TestEqual(FString::Printf(TEXT("keyed at %.0f mm the lens plays 20 mm"), Keyed), Lens->CurrentFocalLength, 20.f);
        TestEqual(FString::Printf(TEXT("the camera path reads that lens (%.0f mm)"), Keyed), Tan, McpCameraPath::CineLens(20.0, Camera).TanHalfH, 1e-6);
        TestEqual(FString::Printf(TEXT("the readback reads its field of view (%.0f mm)"), Keyed), Fov, static_cast<double>(Lens->GetHorizontalFieldOfView()), 0.01);
        TestTrue(TEXT("wider than the 50 mm it stands at"), Fov > Longer + 1.0);
        Lens->SetCurrentFocalLength(50.f);
    }
    World->DestroyWorld(false);
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
