// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpAudioPrivate.h"
#include "Domains/Audio/Music/McpMusicCheck.h"
#include "Domains/Audio/Music/McpMusicSteps.h"
#include "Domains/Audio/Soundscape/McpSoundscape.h"
#include "Domains/Audio/Soundscape/McpSweetenerSteps.h"

#include "Components/AudioComponent.h"
#include "Containers/Ticker.h"
#include "Quartz/AudioMixerClockHandle.h"
#include "Quartz/QuartzSubsystem.h"
#include "Sound/AmbientSound.h"

namespace
{
// The clock play_sweeteners starts on when the request names none: the adaptive music's.
const TCHAR* const DefaultSweetenerClock = TEXT("MCP_Music");
} // namespace

namespace McpSweetenerSteps
{
bool AwaitClock(UEngineWireSubsystem* Self, const FString& RequestId, UWorld& World, const TSharedPtr<FJsonObject>& Payload, TFunction<void(UEngineWireSubsystem&)> Again)
{
    FString ClockName = DefaultSweetenerClock;
    Payload->TryGetStringField(TEXT("clockName"), ClockName);
    UQuartzSubsystem* Quartz = UQuartzSubsystem::Get(&World);
    UQuartzClockHandle* Clock = Quartz ? Quartz->GetHandleForClock(&World, FName(*ClockName)) : nullptr;
    if (!Clock || Clock->IsClockRunning(&World))
    {
        return false;
    }
    // Read again every tick through the one handle, held meanwhile, until it runs or the time is up.
    const TSharedRef<TStrongObjectPtr<UQuartzClockHandle>> Held = MakeShared<TStrongObjectPtr<UQuartzClockHandle>>(Clock);
    const TWeakObjectPtr<UWorld> Where(&World);
    const TWeakObjectPtr<UEngineWireSubsystem> Owner(Self);
    const double Until = FPlatformTime::Seconds() + ClockSettleSeconds;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Held, Where, Owner, RequestId, Until, Again](float)
    {
        if (Where.IsValid() && !(*Held)->IsClockRunning(Where.Get()) && FPlatformTime::Seconds() < Until)
        {
            return true;
        }
        McpAudioHandlers::McpAudioLatentReply(Owner, RequestId, TEXT("manage_audio play_sweeteners"), Again);
        return false;
    }));
    return true;
}
} // namespace McpSweetenerSteps

namespace McpAudioHandlers
{
// play_sweeteners: every emitter started on the next beat of a Quartz clock (the music's when it runs), and the drift
// between the clock's beat subdivision and the graph's own tick.
void PlaySweeteners(UEngineWireSubsystem* Self, const FString& RequestId, UWorld* World, const TSharedPtr<FJsonObject>& Payload, const FString& Prefix, double PeriodS,
                    TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // The ticks a beat, a whole number, refused outside its range before any clock or emitter is touched. The handler
    // has held the graph's tick to its range and the emitters to the asset asked.
    double Bpm = 0.0, Subdivision = 1.0;
    FString Error;
    if (!McpSoundscape::ReadNumber(Payload, TEXT("subdivision"), 1.0, 8.0, true, Subdivision, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error + TEXT(" No emitter was started."), TEXT("INVALID_ARGUMENT"));
        return;
    }
    const TArray<McpSweetenerSteps::FEmitter> Placed = McpSweetenerSteps::Emitters(World, Prefix);
    UQuartzSubsystem* Quartz = UQuartzSubsystem::Get(World);
    if (Placed.Num() == 0 || !Quartz)
    {
        Self->SendAutomationError(Socket, RequestId, Quartz ? *FString::Printf(TEXT("No sweetener emitters for prefix %s (compile_sweeteners places them)."), *Prefix) : TEXT("This world has no Quartz subsystem."),
                                  Quartz ? TEXT("ACTOR_NOT_FOUND") : TEXT("NOT_AVAILABLE"));
        return;
    }
    FString ClockName = DefaultSweetenerClock;
    Payload->TryGetStringField(TEXT("clockName"), ClockName);
    const double TickS = double(float(PeriodS));
    UQuartzClockHandle* Clock = Quartz->GetHandleForClock(World, FName(*ClockName));
    const bool bShared = Clock != nullptr;
    // A clock of that name that is paused or stopped would hold the emitters' start for as long as it stands: refused,
    // naming it, before any emitter is stopped (its owner starts it again; this call does not take it over). One started
    // just before the call has had ClockSettleSeconds to read running (McpSweetenerSteps::AwaitClock, in the handler).
    if (Clock && !Clock->IsClockRunning(World))
    {
        Self->SendAutomationError(Socket, RequestId,
                                  FString::Printf(TEXT("Quartz clock %s is paused or stopped: start it again, or give another clockName (a new clock starts at the graph's tick). No emitter was stopped or started."),
                                                  *ClockName),
                                  TEXT("INVALID_STATE"));
        return;
    }
    // bpm is a new clock's tempo only, held to the tempi compile_sweeteners takes (a tempo of 0 or below would drift
    // without bound) and refused outside them before a clock is made; a running clock keeps its own, and bpm is not read.
    const bool bBpmGiven = Payload->HasField(TEXT("bpm"));
    if (!Clock && !McpSoundscape::ReadNumber(Payload, TEXT("bpm"), 30.0, 300.0, false, Bpm, Error))
    {
        Self->SendAutomationError(Socket, RequestId, Error + TEXT(" No emitter was started."), TEXT("INVALID_ARGUMENT"));
        return;
    }
    if (!Clock)
    {
        Clock = Quartz->CreateNewClock(World, FName(*ClockName), FQuartzClockSettings(), true);
        if (!Clock)
        {
            Self->SendAutomationError(Socket, RequestId, TEXT("Quartz made no clock (no audio device for this world)."), TEXT("NOT_AVAILABLE"));
            return;
        }
        Bpm = bBpmGiven ? Bpm : 60.0 / (TickS * Subdivision);
        FQuartzQuantizationBoundary Now(EQuartzCommandQuantization::None);
        Clock->SetBeatsPerMinute(World, Now, FOnQuartzCommandEventBP(), Clock, float(Bpm));
        Clock->StartClock(World, Clock);
    }
    else
    {
        Bpm = Clock->GetBeatsPerMinute(World);
    }
    FQuartzQuantizationBoundary NextBeat(EQuartzCommandQuantization::Beat, 1.f, EQuarztQuantizationReference::BarRelative, true);
    for (const McpSweetenerSteps::FEmitter& Each : Placed)
    {
        if (UAudioComponent* Component = Each.Actor->GetAudioComponent())
        {
            Component->Stop();
            Component->PlayQuantized(World, Clock, NextBeat, FOnQuartzCommandEventBP());
        }
    }
    // Quartz counts a beat from its float BPM; the graph its tick from its float period: the drift over an hour.
    const double Rate = 48000.0;
    const double Beat = 60.0 / double(float(Bpm)) * Rate, Tick = McpMusicCheck::EnginePeriodFrames(PeriodS, Rate) * Subdivision;
    const double DriftMsPerHour = FMath::Abs(Beat - Tick) * (3600.0 * Rate / Tick) / Rate * 1000.0;
    TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
    Resp->SetStringField(TEXT("clockName"), ClockName);
    Resp->SetBoolField(TEXT("sharedClock"), bShared);
    Resp->SetNumberField(TEXT("bpm"), McpMusicSteps::Round(double(float(Bpm)), 1e-4));
    Resp->SetNumberField(TEXT("tickSeconds"), McpMusicSteps::Round(TickS, 1e-6));
    Resp->SetNumberField(TEXT("subdivision"), Subdivision);
    Resp->SetNumberField(TEXT("quartzDriftMsPerHour"), McpMusicSteps::Round(DriftMsPerHour, 1e-4));
    Resp->SetNumberField(TEXT("emitters"), Placed.Num());
    Resp->SetStringField(TEXT("startsOn"), TEXT("the next beat of the clock"));
    McpHandlerUtils::MarkNoAssetsChanged(Resp);
    const FString Message = FString::Printf(TEXT("%d sweetener emitters start on the next beat of Quartz clock %s (%.3f BPM, %s); drift against the graph's tick %.3f ms an hour.%s"), Placed.Num(),
                                            *ClockName, double(float(Bpm)), bShared ? TEXT("shared") : TEXT("new"), DriftMsPerHour,
                                            bShared && bBpmGiven ? TEXT(" bpm was not used: the running clock keeps its own tempo.") : TEXT(""));
    Resp->SetStringField(TEXT("message"), Message);
    Self->SendAutomationResponse(Socket, RequestId, true, Message, Resp);
}
} // namespace McpAudioHandlers
