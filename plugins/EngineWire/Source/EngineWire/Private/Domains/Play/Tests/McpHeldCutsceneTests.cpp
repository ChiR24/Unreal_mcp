// McpHeldCutsceneTests.cpp — a moment of a cutscene held for a look (sequence pause with startTime) is over when a Play
// begins: the Sequencer it left open took hold of the running game's actors, so a level played as it stood at second
// 32.5 of its cutscene, and every read after it said the same.

#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Channels/MovieSceneBoolChannel.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/Sequence/McpSeqEditorSupport.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Tracks/MovieSceneVisibilityTrack.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpHeldCutsceneTest, "EngineWire.Play.HeldCutscene",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace McpHeldCutsceneTest
{
// A cutscene of two seconds that hides Shown from its first frame to its last.
ULevelSequence* Hiding(AActor& Shown)
{
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpHeld_%s/SEQ_Held"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    ULevelSequence* Sequence = NewObject<ULevelSequence>(Package, TEXT("SEQ_Held"), RF_Public | RF_Standalone | RF_Transactional);
    Sequence->Initialize();
    UMovieScene* MovieScene = Sequence->GetMovieScene();
    MovieScene->SetPlaybackRange(FFrameNumber(0), MovieScene->GetTickResolution().AsFrameNumber(2.0).Value);
    const FGuid Actor = MovieScene->AddPossessable(Shown.GetActorLabel(), Shown.GetClass());
    Sequence->BindPossessableObject(Actor, Shown, Shown.GetWorld());
    UMovieSceneVisibilityTrack* Track = MovieScene->AddTrack<UMovieSceneVisibilityTrack>(Actor);
    Track->SetPropertyNameAndPath(TEXT("bHidden"), TEXT("bHidden"));
    UMovieSceneSection* Section = Track->CreateNewSection();
    Section->SetRange(TRange<FFrameNumber>::All());
    Section->GetChannelProxy().GetChannel<FMovieSceneBoolChannel>(0)->SetDefault(false);
    Track->AddSection(*Section);
    return Sequence;
}

bool IsOpen(ULevelSequence* Sequence)
{
    return McpSequence::FindOpenSequencer(Sequence).IsValid();
}
} // namespace McpHeldCutsceneTest

bool FMcpHeldCutsceneTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpHeldCutsceneTest;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning() || !McpHandlerUtils::CanOpenEditorWindows())
    {
        AddInfo(TEXT("No level, a Play that runs already, or an editor that opens no windows: nothing to test on."));
        return true;
    }
    const bool bLevelWasDirty = World->GetOutermost()->IsDirty();
    AActor* Actor = World->SpawnActor<AStaticMeshActor>();
    Actor->Tags.Add(TEXT("McpHeldCutscene"));
    ULevelSequence* Sequence = Hiding(*Actor);
    UAssetEditorSubsystem* Editors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
    const auto Hold = [this, Sequence]
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("subAction"), TEXT("pause"));
        Payload->SetStringField(TEXT("path"), Sequence->GetPathName());
        Payload->SetNumberField(TEXT("startTime"), 1.0);
        const FString Id = TEXT("held-cutscene-test");
        const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_sequence"), Payload, nullptr); }, false);
        TestTrue(FString::Printf(TEXT("the cutscene is held at one second (%s)"), *Reply.Message), Reply.bSuccess);
    };

    // One a person has open stays, though a call moves its playhead.
    Editors->OpenEditorForAsset(Sequence);
    Hold();
    TestTrue(TEXT("held, it hides the actor of the level"), Actor->IsHidden());
    McpSequence::CloseOpenedByCalls();
    TestTrue(TEXT("a cutscene a person opened stays open"), IsOpen(Sequence));
    Editors->CloseAllEditorsForAsset(Sequence);
    TestFalse(TEXT("closed, the level is as it was"), Actor->IsHidden());

    Hold();
    TestTrue(TEXT("held for a call"), IsOpen(Sequence) && Actor->IsHidden());
    McpPlaySession::RequestPlay();

    const double Until = FPlatformTime::Seconds() + 60.0;
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Until, Sequence, Actor, Frame = uint64(0)]() mutable -> bool
    {
        const UWorld* Game = McpHandlerUtils::GetPlayWorld();
        const bool bPlays = Game && Game->HasBegunPlay();
        Frame = bPlays && Frame == 0 ? GFrameCounter + 5 : Frame;
        if ((!bPlays || GFrameCounter < Frame) && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestTrue(TEXT("a Play that begins closes it, and the level is as it was"), !IsOpen(Sequence) && !Actor->IsHidden());
        const AActor* Played = nullptr;
        for (TActorIterator<AStaticMeshActor> It(Game); Game && It; ++It)
        {
            Played = It->ActorHasTag(TEXT("McpHeldCutscene")) ? *It : Played;
        }
        TestTrue(TEXT("and the game's actor is not hidden either"), Played && !Played->IsHidden());
        GEditor->RequestEndPlayMap();
        return true;
    }));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Until, bLevelWasDirty, Held = TWeakObjectPtr<AActor>(Actor), Made = TWeakObjectPtr<ULevelSequence>(Sequence)]() -> bool
    {
        if (McpHandlerUtils::IsPlaySessionRunning() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        if (AActor* Left = Held.Get())
        {
            UPackage* Level = Left->GetWorld()->GetOutermost();
            Left->GetWorld()->DestroyActor(Left);
            Level->SetDirtyFlag(bLevelWasDirty);
        }
        if (ULevelSequence* Left = Made.Get())
        {
            GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->CloseAllEditorsForAsset(Left);
            Left->ClearFlags(RF_Public | RF_Standalone);
            Left->GetPackage()->SetDirtyFlag(false);
            Left->MarkAsGarbage();
        }
        return true;
    }));
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
