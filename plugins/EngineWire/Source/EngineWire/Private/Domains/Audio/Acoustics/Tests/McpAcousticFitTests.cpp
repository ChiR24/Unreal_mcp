// Copyright (c) 2025 EngineWire Contributors

// The engine's plate reverb as the fit hears it: no more of it than the window asked for, and every reading the fit
// cannot bring into tolerance named in its notes.

#include "Domains/Audio/Acoustics/McpAcousticReverb.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticListenWindowTest, "EngineWire.Audio.AcousticReverb.Window", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A 0.1 s window holds too little of a 0.6 s plate decay to measure its T30; the full window measures it.
bool FMcpAcousticListenWindowTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticReverb::FParams Params;
    Params.DecayTime = 0.6f;
    TestFalse(TEXT("0.1 s is read as 0.1 s: no T30 in it"), McpAcousticReverb::Listen(Params, 0.05, 48000.0, 0.1).bT30Read);
    TestTrue(TEXT("the whole decay measures its T30"), McpAcousticReverb::Listen(Params, 0.05).bT30Read);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAcousticSolveNotesTest, "EngineWire.Audio.AcousticReverb.Notes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A room whose late sound is twenty times brighter than its mid bands is past the plate's input low-pass: the fit stops
// there and its notes name the late high over mid energy it still misses.
bool FMcpAcousticSolveNotesTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    McpAcousticReverb::FTarget Target;
    Target.T30Mid = 1.2;
    Target.T30HighRatio = 0.8;
    Target.LateHighRatio = 20.0;
    Target.EarlyLateDb = -3.0;
    Target.EarlyHighRatio = 0.8;
    Target.MixingTime = 0.04;
    Target.ReflectionsDelay = 0.008;
    Target.WetOverDry = 0.5;
    McpAcousticReverb::FHeard Heard;
    TArray<FString> Notes;
    McpAcousticReverb::Solve(Target, Heard, Notes);
    TestTrue(FString::Printf(TEXT("late high over mid %.3f, short of 20"), Heard.LateHighRatio), Heard.LateHighRatio < 20.0 / 1.26);
    TestTrue(TEXT("the notes name it"), Notes.ContainsByPredicate([](const FString& Note) { return Note.Contains(TEXT("late high over mid energy")); }));
    return true;
}
#endif
