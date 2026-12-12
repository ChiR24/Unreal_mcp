// Copyright (c) 2025 EngineWire Contributors

// A MetaSound a compiler owns, put back from the state kept when it was taken once a later step fails: its document
// holds what it held before the write, and its builder reads that document again (a write after the restore builds on
// it); a MetaSound made by hand at the path is refused.

#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_MODAL_GRAPH
#include "Domains/Audio/McpMetaSoundReader.h"
#include "Domains/Audio/McpMetaSoundWriter.h"

namespace McpAudioOutputsTestCases
{
int32 Nodes(UMetaSoundSource& Sound)
{
    TScriptInterface<IMetaSoundDocumentInterface> Document(&Sound);
    return FMcpMetaSoundReader(Document->GetConstDocument()).Graph.Nodes.Num();
}

// Modes at 1, 2, 3 kHz ... each ringing 0.2 s: each is its own band pass in the written graph. False when one is not a
// mode the engine's band pass rings.
bool Strike(int32 Modes, McpModalSynth::FBank& Bank, FString& OutError)
{
    Bank.SampleRate = 48000.0;
    Bank.ContactS = 0.0005;
    Bank.Seconds = 0.2;
    for (int32 M = 1; M <= Modes; ++M)
    {
        McpModalSynth::FTarget Target;
        Target.Hz = 1000.0 * M;
        Target.T60 = 0.2;
        Target.DecayPerS = 6.907755278982137 / Target.T60;
        Target.Amplitude = 1.0 / M;
        Bank.Targets.Add(Target);
    }
    return McpModalSynth::Calibrate(Bank, &OutError);
}

void Drop(UObject* Asset)
{
    if (Asset)
    {
        Asset->ClearFlags(RF_Public | RF_Standalone);
        Asset->MarkAsGarbage();
    }
}
} // namespace McpAudioOutputsTestCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioOutputsMetaSoundTest, "EngineWire.Audio.AudioOutputs.MetaSound", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAudioOutputsMetaSoundTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpAudioOutputsTestCases;
    const FString Folder = TEXT("/Temp/EngineWireTests/AudioOutputs"), Owner = TEXT("compile_impact_sound:test");
    FString Error, Code;
    McpAudioOutputs::FOutputs First(Owner);
    UMetaSoundSource* Sound = First.Take<UMetaSoundSource>(Folder, TEXT("MS_Owned"), Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("a new MetaSound is made (%s)"), *Error), Sound))
    {
        return false;
    }
    TestTrue(TEXT("and said to be made by this call"), First.Created(*Sound));
    McpModalSynth::FBank One, Three;
    const bool bCalibrated = Strike(1, One, Error) && Strike(3, Three, Error);
    if (!TestTrue(TEXT("the strikes' modes are ones the engine's band pass rings: ") + Error, bCalibrated))
    {
        Drop(Sound);
        return false;
    }
    {
        TScriptInterface<IMetaSoundDocumentInterface> Document(Sound);
        FMetaSoundFrontendDocumentBuilder Builder(Document);
        Builder.InitDocument();
    }
    const bool bOne = McpModalGraph::Write(*Sound, One, Error);
    const int32 Before = Nodes(*Sound);
    First.Keep();
    Sound->GetOutermost()->SetDirtyFlag(false);

    McpAudioOutputs::FOutputs Same(Owner);
    UMetaSoundSource* Again = Same.Take<UMetaSoundSource>(Folder, TEXT("MS_Owned"), Error, Code);
    TestTrue(TEXT("its owner takes it back, as one it did not make"), bOne && Again == Sound && !Same.Created(*Sound));
    const bool bThree = Again && McpModalGraph::Write(*Again, Three, Error);
    const int32 Written = Nodes(*Sound);
    TestTrue(FString::Printf(TEXT("a larger bank is written over it (%d nodes, then %d): %s"), Before, Written, *Error), bThree && Written > Before);
    Same.Restore();
    TestEqual(TEXT("a failure after the write puts its document back"), Nodes(*Sound), Before);
    TestFalse(TEXT("and leaves it clean"), Sound->GetOutermost()->IsDirty());
    const bool bRewritten = McpModalGraph::Write(*Sound, Three, Error) && Nodes(*Sound) == Written;
    TestTrue(FString::Printf(TEXT("its builder reads the document put back: a write after it builds on it (%s)"), *Error), bRewritten);

    UPackage* Package = CreatePackage(*(Folder / TEXT("MS_Hand")));
    UMetaSoundSource* Hand = NewObject<UMetaSoundSource>(Package, TEXT("MS_Hand"), RF_Public | RF_Standalone);
    McpAudioOutputs::FOutputs Compile(Owner);
    TestFalse(TEXT("a MetaSound made by hand is not rewritten"), Compile.Check(Folder, TEXT("MS_Hand"), UMetaSoundSource::StaticClass(), Error, Code));
    TestEqual(TEXT("as ASSET_EXISTS"), Code, FString(TEXT("ASSET_EXISTS")));
    Drop(Hand);
    Drop(Sound);
    return true;
}
#endif
