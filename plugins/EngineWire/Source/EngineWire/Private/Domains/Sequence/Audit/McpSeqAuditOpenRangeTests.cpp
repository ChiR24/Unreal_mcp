// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Sequence/Audit/McpSeqAudit.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "LevelSequence.h"
#include "Misc/AutomationTest.h"
#include "MovieScene.h"
#include "Tracks/MovieSceneSubTrack.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSeqAuditOpenRangeTest, "EngineWire.Sequence.AuditOpenRange",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A section that runs forever on one side or both (Sequencer's infinite sections) has no frame to print: the reader
// asserted on it. It is read, never named outside the playback range, and the audit judges the sequence.
bool FMcpSeqAuditOpenRangeTest::RunTest(const FString&)
{
    ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), TEXT("LS_OpenRangeTest"));
    Sequence->Initialize();
    UMovieScene* Scene = Sequence->GetMovieScene();
    Scene->SetPlaybackRange(FFrameNumber(0), 2400);
    UMovieSceneSubTrack* Track = Cast<UMovieSceneSubTrack>(MCP_ADD_MOVIESCENE_TRACK(Scene, UMovieSceneSubTrack::StaticClass()));
    const TRange<FFrameNumber> Ranges[] = {TRange<FFrameNumber>::All(), TRange<FFrameNumber>::AtLeast(FFrameNumber(9600)),
                                           TRange<FFrameNumber>::LessThan(FFrameNumber(-800)), TRange<FFrameNumber>(FFrameNumber(9600), FFrameNumber(12000))};
    for (const TRange<FFrameNumber>& Range : Ranges)
    {
        UMovieSceneSection* Section = Track->CreateNewSection();
        Section->SetRange(Range);
        Track->AddSection(*Section);
    }
    McpSeqAudit::FRead Read;
    McpSeqAudit::ReadBindings(*Sequence, nullptr, Read);
    TArray<TSharedPtr<FJsonValue>> Cuts;
    FString Error;
    const TArray<McpSeqAudit::FFinding> Findings = McpSeqAudit::Judge(Read, Cuts, &Error);
    TestTrue(FString::Printf(TEXT("the rules run (%s)"), *Error), Error.IsEmpty());
    int32 Outside = 0;
    for (const McpSeqAudit::FFinding& F : Findings) Outside += F.Kind == TEXT("section_outside_range");
    TestEqual(TEXT("only the bounded section past the playback range is named"), Outside, 1);
    return true;
}
#endif
