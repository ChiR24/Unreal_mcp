// Copyright (c) 2025 EngineWire Contributors

// A MetaSound a compiler owns, put back from the state kept when it was taken once a later step fails: its document
// holds what it held before the write, and its builder reads that document again (a write after the restore builds on
// it); a MetaSound made by hand at the path is refused. An output's package metadata (a score's kept timing) is put
// back with it. An output made inside an undo step is no part of it: undo leaves it whole, and a refused compile takes
// back its own step and no earlier one.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Audio/Acoustics/McpAcousticPlace.h"
#include "Domains/Audio/Modal/McpModalGraph.h"
#include "Domains/Audio/Outputs/McpAudioOutputs.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"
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

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/Guid.h"
#include "Sound/SoundAttenuation.h"
#include "UObject/MetaData.h"

namespace McpAudioOutputsMetaCases
{
#if MCP_HAS_PACKAGE_METADATA_STRUCT
FMetaData& Meta(const UObject& Asset)
{
    return Asset.GetOutermost()->GetMetaData();
}
#else
UMetaData& Meta(const UObject& Asset)
{
    return *Asset.GetOutermost()->GetMetaData();
}
#endif
} // namespace McpAudioOutputsMetaCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioOutputsMetadataTest, "EngineWire.Audio.AudioOutputs.Metadata", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpAudioOutputsMetadataTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpAudioOutputsMetaCases::Meta;
    // compile_adaptive_music keeps its timing in the score's package metadata just before it saves: a save that fails
    // then must put that back too, or the score's kept timing no longer matches the graph put back.
    const FString Folder = TEXT("/Temp/EngineWireTests/AudioOutputs"), Owner = TEXT("compile_adaptive_music:test");
    const FString Name = FString::Printf(TEXT("ATT_Kept_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
    const TCHAR* const Timing = TEXT("EngineWire.Test.Timing");
    const TCHAR* const Added = TEXT("EngineWire.Test.Added");
    FString Error, Code;
    McpAudioOutputs::FOutputs First(Owner);
    USoundAttenuation* Asset = First.Take<USoundAttenuation>(Folder, Name, Error, Code);
    if (!TestNotNull(FString::Printf(TEXT("a new output is made (%s)"), *Error), Asset))
    {
        return false;
    }
    Meta(*Asset).SetValue(Asset, Timing, TEXT("120 BPM"));
    Asset->Attenuation.FalloffDistance = 1500.f;
    First.Keep();
    Asset->GetOutermost()->SetDirtyFlag(false);

    McpAudioOutputs::FOutputs Again(Owner);
    TestTrue(TEXT("its owner takes it back"), Again.Take<USoundAttenuation>(Folder, Name, Error, Code) == Asset);
    Meta(*Asset).SetValue(Asset, Timing, TEXT("90 BPM"));
    Meta(*Asset).SetValue(Asset, Added, TEXT("written by the call"));
    Asset->Attenuation.FalloffDistance = 900.f;
    Asset->MarkPackageDirty();
    Again.Restore();
    TestEqual(TEXT("a failure after the write puts its state back"), Asset->Attenuation.FalloffDistance, 1500.f);
    TestEqual(TEXT("and its package metadata"), Meta(*Asset).GetValue(Asset, Timing), FString(TEXT("120 BPM")));
    TestFalse(TEXT("without what the call added there"), Meta(*Asset).HasValue(Asset, Added));
    TestFalse(TEXT("and leaves it clean"), Asset->GetOutermost()->IsDirty());
    TestTrue(FString::Printf(TEXT("its owner can still rewrite it (%s)"), *Error),
             McpAudioOutputs::FOutputs(Owner).Check(Folder, Name, USoundAttenuation::StaticClass(), Error, Code));
    Asset->ClearFlags(RF_Public | RF_Standalone);
    Asset->MarkAsGarbage();
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && MCP_HAS_SWEETENERS
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "Sound/AmbientSound.h"
#include "Sound/ReverbEffect.h"
#include "Sound/SoundWave.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioOutputsUndoTest, "EngineWire.Audio.AudioOutputs.Undo", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// compile_sweeteners, as an agent meets it: its reply says that undo takes it back, and one undo does. A MetaSound it made
// stays as it was saved: recorded in the step, undo left it dead over its file, and the engine ended the editor on it.
// Compiled again, the step holds the graph too, and undo gives the earlier one back.
bool FMcpAudioOutputsUndoTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    if (!TestNotNull(TEXT("an editor level"), World))
    {
        return false;
    }
    const bool bWasDirty = World->GetOutermost()->IsDirty();
    McpSweeteners::FSpec Spec;
    for (const TCHAR* Path : {TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"), TEXT("/Engine/EngineSounds/1kSineTonePing.1kSineTonePing")})
    {
        McpMusicScore::FStem& Stem = Spec.Sounds.AddDefaulted_GetRef();
        Stem.Path = Path;
        Stem.Wave = LoadObject<USoundWave>(nullptr, Path);
        Stem.SampleRate = 48000.0;
        if (!TestNotNull(FString::Printf(TEXT("the engine's %s"), Path), Stem.Wave))
        {
            return false;
        }
    }
    const TStrongObjectPtr<UMetaSoundSource> Probe(McpMetaSoundRender::MakeProbe(TEXT("OutputsUndoProbe"), nullptr));
    McpSweetenerSteps::FPlan Plan;
    Plan.World = World;
    Plan.Level = World->GetCurrentLevel();
    Plan.Prefix = TEXT("McpOutputsUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    Plan.AssetPath = TEXT("/Game/McpOutputsUndo/MS_") + Plan.Prefix;
    Plan.At = {FVector(0.0, 0.0, 100.0), FVector(500.0, 0.0, 100.0)};
    Plan.Seeds = McpSweeteners::Seeds(7, Plan.At.Num());
    Plan.SeedDefault = Plan.Seeds[0];
    Plan.Rates = McpMetaSoundRender::RatesOf(*Probe, Spec.Sounds[0].SampleRate);
    const auto Emitters = [World, &Plan]() { return McpSweetenerSteps::Emitters(World, Plan.Prefix); };
    const int32 First = Plan.SeedDefault;
    for (const bool bNew : {true, false})
    {
        const FString Which = bNew ? TEXT("a new MetaSound: ") : TEXT("its own again: ");
        Plan.SeedDefault = bNew ? First : First + 1000;
        const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
        McpSweetenerSteps::FProof Proof;
        FString Error, Code;
        UMetaSoundSource* Sound = McpSweetenerSteps::WriteAndPlace(*World, Plan, Spec, Proof, Reply, Error, Code);
        if (!TestNotNull(FString::Printf(TEXT("%sthe graph is saved and its emitters placed (%s %s)"), *Which, *Code, *Error), Sound))
        {
            break;
        }
        const auto SeedOf = [Sound]()
        {
            McpSweeteners::FWritten Read;
            FString Why;
            return IsValid(Sound) && McpSweeteners::ReadBack(*Sound, Read, Why) ? Read.SeedDefault : INDEX_NONE;
        };
        const TSharedPtr<FJsonObject>* Undo = nullptr;
        TestTrue(Which + TEXT("the reply says that undo takes it back"), Reply->TryGetObjectField(TEXT("undo"), Undo) && (*Undo)->GetBoolField(TEXT("undoable")));
        TestEqual(Which + TEXT("and names the MetaSound it leaves"), Undo && (*Undo)->HasField(TEXT("assetsKept")), bNew);
        TestTrue(Which + TEXT("two emitters stand in the level, over the graph"), Emitters().Num() == 2 && SeedOf() == Plan.SeedDefault);
        TestTrue(Which + TEXT("one undo"), GEditor->UndoTransaction());
        TestEqual(Which + TEXT("takes the emitters out"), Emitters().Num(), 0);
        TestEqual(Which + TEXT("and leaves the first graph"), SeedOf(), First);
        TestEqual(Which + TEXT("saved, unless it gave that graph back"), Sound->GetOutermost()->IsDirty(), !bNew);
    }
    for (const McpSweetenerSteps::FEmitter& Left : Emitters())
    {
        World->EditorDestroyActor(Left.Actor, false);
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("audio outputs undo test")));
    McpSafeOperations::McpDeleteAssetAndFile(Plan.AssetPath);
    World->GetOutermost()->SetDirtyFlag(bWasDirty);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioOutputsTakeBackTest, "EngineWire.Audio.AudioOutputs.TakeBack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A compile refused after it made its output, as compile_impact_sound may be: nothing of it was recorded, so the step on top
// is an earlier compile's, of the same title. It was undone in its place.
bool FMcpAudioOutputsTakeBackTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    USceneComponent* Earlier = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transactional);
    const FText Title = FText::FromString(TEXT("Outputs Test Compile"));
    {
        const FMcpScopedEditorTransaction Step(Title, EMcpMutationDurability::EditorStateOnly, {Earlier});
        Earlier->ComponentTags.Add(TEXT("Written"));
    }
    McpAudioOutputs::FOutputs Outputs(TEXT("test:take-back"));
    FString Error, Code;
    FMcpScopedEditorTransaction Step(Title, EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
    const FString Name = TEXT("RE_TakeBack_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const TWeakObjectPtr<UReverbEffect> Made = Outputs.Take<UReverbEffect>(TEXT("/Temp/EngineWireTests/AudioOutputs"), Name, Error, Code);
    TestTrue(FString::Printf(TEXT("an output is made inside the step (%s)"), *Error), Made.IsValid());
    McpAcousticPlace::TakeBack(Step, Outputs);
    TestFalse(TEXT("refused, the compile leaves none"), Made.IsValid());
    TestEqual(TEXT("and what the earlier one wrote stays"), Earlier->ComponentTags.Num(), 1);
    GEditor->ResetTransaction(FText::FromString(TEXT("audio outputs take back test")));
    return true;
}
#endif
