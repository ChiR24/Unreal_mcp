// Copyright (c) 2025 EngineWire Contributors

#if MCP_HAS_SUBMIX_CONVOLUTION_REVERB

// What audit_impulse_response measures of a volume's route, and what a bake changes before it stands: a route whose
// submix plays at other than the engine's default levels, or whose chain the volume overrides, is not measured as a
// whole; a bake writes its preset's fields only, and the running audio device hears them once Apply passes them on.

#include "Domains/Audio/Convolution/McpConvolutionRoute.h"
#include "Domains/Audio/Convolution/McpConvolutionWrite.h"
#include "EffectConvolutionReverb.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Sound/AudioVolume.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/SubmixEffectConvolutionReverb.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace McpConvolutionRouteTestCases
{
// The submix's wet level turned down, by whichever name the engine gives it: its dB modulation destination's base value,
// or its linear float before those.
void TurnWetDown(USoundSubmix& Submix)
{
    if (const FStructProperty* Destination = FindFProperty<FStructProperty>(USoundSubmix::StaticClass(), TEXT("WetLevelModulation")))
    {
        if (const FFloatProperty* Value = FindFProperty<FFloatProperty>(Destination->Struct, TEXT("Value")))
        {
            Value->SetPropertyValue_InContainer(Destination->ContainerPtrToValuePtr<void>(&Submix), -20.0f);
        }
    }
    else if (const FFloatProperty* Linear = FindFProperty<FFloatProperty>(USoundSubmix::StaticClass(), TEXT("WetLevel")))
    {
        Linear->SetPropertyValue_InContainer(&Submix, 0.1f);
    }
}
} // namespace McpConvolutionRouteTestCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionRouteTest, "EngineWire.Audio.Convolution.Route", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// In a world of its own: a volume sending to a submix that runs one convolution is measured; turned down after its chain,
// or with its chain overridden by the volume, it is not; a bake's write puts the levels back.
bool FMcpConvolutionRouteTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("RouteTest")), nullptr, true);
    if (!TestNotNull(TEXT("a world of its own"), World))
    {
        return false;
    }
    World->GetOutermost()->SetFlags(RF_Transient);
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    AAudioVolume* Volume = World->SpawnActor<AAudioVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    USoundSubmix* Submix = NewObject<USoundSubmix>(GetTransientPackage());
    USubmixEffectConvolutionReverbPreset* Preset = NewObject<USubmixEffectConvolutionReverbPreset>(GetTransientPackage());
    if (!TestNotNull(TEXT("a volume"), Volume))
    {
        World->DestroyWorld(false);
        return false;
    }
    Submix->SubmixEffectChain.Add(Preset);
    McpConvolutionWrite::SendTo(*Volume, Submix);
    McpConvolutionRoute::FRoute Route = McpConvolutionRoute::RouteOf(*Volume);
    TestTrue(TEXT("one send to one convolution is measured: ") + Route.Unsupported, Route.Preset == Preset && Route.Unsupported.IsEmpty());
    McpConvolutionRouteTestCases::TurnWetDown(*Submix);
    TestTrue(TEXT("its submix's wet level is read"), McpConvolutionRoute::LevelsChanged(*Submix));
    Route = McpConvolutionRoute::RouteOf(*Volume);
    TestTrue(TEXT("a submix turned down after its chain is not measured: ") + Route.Unsupported, Route.Unsupported.Contains(TEXT("level")));
    McpConvolutionRoute::ResetLevels(*Submix);
    TestTrue(TEXT("measured again at the default levels"), McpConvolutionRoute::RouteOf(*Volume).Unsupported.IsEmpty());
    FAudioVolumeSubmixOverrideSettings Override;
    Override.Submix = Submix;
    Volume->SetSubmixOverrideSettings({Override});
    Route = McpConvolutionRoute::RouteOf(*Volume);
    TestTrue(TEXT("a chain the volume overrides is not measured: ") + Route.Unsupported, Route.Unsupported.Contains(TEXT("overrides")));
    World->DestroyWorld(false);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpConvolutionWriteHeldTest, "EngineWire.Audio.Convolution.WriteHeldBack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A bake's write changes the preset's fields only: what its effects read (its settings as the audio render thread takes
// them) stays as it was until Apply, so a bake refused part way leaves the running device playing what it played.
bool FMcpConvolutionWriteHeldTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UAudioImpulseResponse* Ir = NewObject<UAudioImpulseResponse>(GetTransientPackage());
    USubmixEffectConvolutionReverbPreset* Preset = NewObject<USubmixEffectConvolutionReverbPreset>(GetTransientPackage());
    USoundSubmix* Submix = NewObject<USoundSubmix>(GetTransientPackage());
    FSubmixEffectConvolutionReverbSettings Before = Preset->Settings;
    Before.WetVolumeDb = -6.0f;
    Preset->SetSettings(Before); // what the device played before the bake
    McpConvolutionSynth::FImpulse Impulse;
    Impulse.SampleRate = 48000.0;
    Impulse.Left = {1.0f, 0.5f, 0.25f};
    Impulse.Right = Impulse.Left;
    McpConvolutionWrite::Write(Impulse, 1.0, *Ir, *Preset, *Submix);
    TestEqual(TEXT("the write is in the preset"), Preset->Settings.WetVolumeDb, 0.0f);
    TestTrue(TEXT("and plays the new impulse response"), Preset->ImpulseResponse == Ir && Submix->SubmixEffectChain.Num() == 1);
    TestEqual(TEXT("its effects still read what they played"), Preset->GetSettings().WetVolumeDb, -6.0f);
    McpConvolutionWrite::Apply(*Preset);
    TestEqual(TEXT("until Apply passes the write on"), Preset->GetSettings().WetVolumeDb, 0.0f);
    return true;
}
#endif

#endif
