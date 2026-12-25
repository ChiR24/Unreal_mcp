// Copyright (c) 2025 EngineWire Contributors

#include "Testing/McpIsolatedTest.h"
#include "Domains/Environment/Weather/McpWeatherCycle.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/LightComponent.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Safety/McpSafeOperations.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherCycleTest, "EngineWire.Environment.WeatherCycle",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: at an equinox the noon sun stands at 90 degrees less the latitude and rises at six; at midsummer at 45
// degrees north it stands at 68.4 degrees, due south at noon and in the east in the morning. A schedule repeats over the
// day, the chain is the same for a seed and keeps to the states allowed, and full persistence keeps one state. The day
// loops: midnight at its end is midnight at its start. No sun lights below the horizon, and the keys hold sunrise,
// sunset and every boundary.
bool FMcpWeatherCycleTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpWeatherCycle;
    TestTrue(TEXT("equinox noon on the equator: overhead"), FMath::IsNearlyEqual(SunAt(0.0, 80, 12.0).ElevationDeg, 90.0, 1.5));
    TestTrue(TEXT("equinox noon at 45: 45 up"), FMath::IsNearlyEqual(SunAt(45.0, 80, 12.0).ElevationDeg, 45.0, 1.5));
    TestTrue(TEXT("equinox: on the horizon at six"), FMath::Abs(SunAt(45.0, 80, 6.0).ElevationDeg) < 1.5);
    const FSun Noon = SunAt(45.0, 172, 12.0);
    TestTrue(TEXT("midsummer noon at 45: 68.4 up"), FMath::IsNearlyEqual(Noon.ElevationDeg, 68.44, 0.5));
    TestTrue(TEXT("due south at noon"), FMath::IsNearlyEqual(Noon.AzimuthDeg, 180.0, 0.5));
    const FSun Morning = SunAt(45.0, 172, 9.0);
    TestTrue(TEXT("in the east in the morning"), Morning.AzimuthDeg > 60.0 && Morning.AzimuthDeg < 180.0);
    TestTrue(TEXT("down at midnight"), SunAt(45.0, 172, 0.0).ElevationDeg < 0.0);

    FCycleSpec Spec;
    Spec.Schedule = {EState::Clear, EState::Rain};
    const TArray<EState> Repeated = States(Spec);
    TestTrue(TEXT("eight 3 h segments, the schedule repeated"), Repeated.Num() == 8 && Repeated[2] == EState::Clear && Repeated[7] == EState::Rain);
    Spec.Schedule.Reset();
    Spec.Seed = 7;
    TestTrue(TEXT("the same chain for a seed"), States(Spec) == States(Spec));
    Spec.Allowed = {EState::Clear, EState::Overcast};
    Spec.Persistence = 0.0;
    bool bKept = true;
    for (const EState State : States(Spec)) bKept &= State == EState::Clear || State == EState::Overcast;
    TestTrue(TEXT("only the states allowed"), bKept);
    Spec.Persistence = 1.0;
    Spec.Allowed.Reset();
    bool bClear = true;
    for (const EState State : States(Spec)) bClear &= State == EState::Clear;
    TestTrue(TEXT("full persistence keeps clear"), bClear);

    Spec.Schedule = {EState::Rain, EState::Clear, EState::Clear, EState::Fog};
    Spec.SegmentHours = 6.0;
    const TArray<EState> Day = States(Spec);
    const FSample Midnight = SampleAt(Spec, Day, 0.0), End = SampleAt(Spec, Day, 24.0);
    TestTrue(TEXT("the day loops"), FMath::IsNearlyEqual(Midnight.FogDensity, End.FogDensity) && Midnight.bRain == End.bRain && FMath::IsNearlyEqual(Midnight.SkyIntensity, End.SkyIntensity));
    TestEqual(TEXT("no sun at midnight"), Midnight.SunIntensity, 0.0);
    TestTrue(TEXT("rain in its segment"), SampleAt(Spec, Day, 3.0).bRain && !SampleAt(Spec, Day, 9.0).bRain);
    TestTrue(TEXT("the full clear sun at noon"), FMath::IsNearlyEqual(SampleAt(Spec, Day, 12.0).SunIntensity, Spec.SunLux, 1e-6));
    TestTrue(TEXT("fog thickens into the fog segment"), SampleAt(Spec, Day, 21.0).FogDensity > SampleAt(Spec, Day, 15.0).FogDensity);
    TestTrue(TEXT("the blend is half way at a boundary"), FMath::IsNearlyEqual(SampleAt(Spec, Day, 18.0).FogDensity, 0.5 * (LookOf(EState::Clear).Fog + LookOf(EState::Fog).Fog), 1e-9));

    double Sunrise = -1.0, Sunset = -1.0;
    const TArray<double> Hours = KeyHours(Spec, Day.Num(), 30.0, Sunrise, Sunset);
    TestTrue(TEXT("a sunrise before a sunset"), Sunrise > 0.0 && Sunset > Sunrise);
    TestTrue(TEXT("from midnight to midnight"), Hours[0] == 0.0 && Hours.Last() == 24.0);
    TestTrue(TEXT("each boundary keyed"), Hours.Contains(6.0) && Hours.Contains(12.0) && Hours.Contains(18.0));
    bool bDark = true;
    for (const double Hour : Hours) bDark &= SampleAt(Spec, Day, Hour).Sun.ElevationDeg > 0.0 || SampleAt(Spec, Day, Hour).SunIntensity == 0.0;
    TestTrue(TEXT("no key lights the sun while it is down"), bDark);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpWeatherCycleUndoTest, "EngineWire.Environment.WeatherCycleUndo",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: a compiled cycle says that undo takes it back, and that one step does: the actor that plays it is gone and
// the sun lights by its colour again. The reply said it could not be undone, since the sequence is saved inside the step
// and the step was described after that save: an agent then kept a day it did not want, or undid the call before instead.
bool FMcpWeatherCycleUndoTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!TestNotNull(TEXT("the subsystem"), Bridge) || !TestNotNull(TEXT("an editor level"), World)) return false;
    const bool bWasDirty = World->GetOutermost()->IsDirty();
    const FString Name = TEXT("LS_McpWeatherUndo_") + FGuid::NewGuid().ToString(EGuidFormats::Digits), Path = TEXT("/Game/McpWeatherUndo/") + Name;
    ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>();
    if (!TestNotNull(TEXT("a sun"), Sun)) return false;
    Sun->SetActorLabel(Name + TEXT("_Sun"));
    Sun->GetLightComponent()->bUseTemperature = false;
    const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("sequencePath"), Path);
    Payload->SetStringField(TEXT("sunActor"), Sun->GetActorLabel());
    Payload->SetNumberField(TEXT("dayLengthSeconds"), 60.0);
    const FMcpCapturedResponse Reply = McpCaptureResponse(TEXT("weather-cycle-undo"), [&]() { McpWeatherCycle::HandleCompileWeatherCycle(*Bridge, TEXT("weather-cycle-undo"), Payload, nullptr); }, false);
    const auto Player = [World, &Name]() { return FindActorByNameInWorldForMcp(World, Name + TEXT("_Player"), true); };
    if (TestTrue(FString::Printf(TEXT("the day is compiled (%s)"), *Reply.Message), Reply.bSuccess && Reply.Result.IsValid()))
    {
        const TSharedPtr<FJsonObject>* Undo = nullptr;
        TestTrue(TEXT("its reply says that undo takes it back"), Reply.Result->TryGetObjectField(TEXT("undo"), Undo) && (*Undo)->GetBoolField(TEXT("undoable")));
        TestTrue(TEXT("an actor plays it, and the sun lights by temperature"), Player() && Sun->GetLightComponent()->bUseTemperature);
        TestTrue(TEXT("one undo"), GEditor->UndoTransaction());
        TestNull(TEXT("takes the actor out"), Player());
        TestFalse(TEXT("and puts the sun back"), static_cast<bool>(Sun->GetLightComponent()->bUseTemperature));
    }
    World->EditorDestroyActor(Sun, false);
    GEditor->ResetTransaction(FText::FromString(TEXT("weather cycle undo test")));
    McpSafeOperations::McpDeleteAssetAndFile(Path);
    World->GetOutermost()->SetDirtyFlag(bWasDirty);
    return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Domains/Environment/Weather/McpWeatherTrackOwner.h"
#include "Tracks/MovieScene3DTransformTrack.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpPreserveWeatherOwnership, "EngineWire.Preservation.WeatherOwnership", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMcpPreserveWeatherOwnership::RunTest(const FString&)
{
    ULevelSequence* Sequence = NewObject<ULevelSequence>();
    Sequence->Initialize();
    UMovieScene* Scene = Sequence->GetMovieScene();
    const FGuid Sun = Scene->AddPossessable(TEXT("Sun"), ADirectionalLight::StaticClass());
    auto* Track = Scene->AddTrack<UMovieScene3DTransformTrack>(Sun);
    if (!TestNotNull(TEXT("sun transform"), Track)) return false;
    auto* Section = CastChecked<UMovieScene3DTransformSection>(Track->CreateNewSection());
    Track->AddSection(*Section);
    TestFalse(TEXT("manual track is not disposable"), McpWeatherCycle::CanReplaceCycle(*Scene));
    Section->SetMask(FMovieSceneTransformMask(EMovieSceneTransformChannel::Rotation));
    McpWeatherCycle::MarkCycle(*Scene);
    TestTrue(TEXT("owned rotation can be refreshed"), McpWeatherCycle::CanReplaceCycle(*Scene));
    Section->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>()[0]->AddLinearKey(FFrameNumber(2), 57.0);
    TestFalse(TEXT("authored translation protects even a tagged track"), McpWeatherCycle::CanReplaceCycle(*Scene));
    TestTrue(TEXT("untouched"), Track->GetAllSections().Contains(Section));
    return true;
}
#endif
