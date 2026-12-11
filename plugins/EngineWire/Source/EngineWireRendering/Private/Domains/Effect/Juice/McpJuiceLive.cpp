// Copyright (c) 2025 EngineWire Contributors
// measure_juice's run (McpJuiceLive.h): the probe spawned in the running game before the player's camera, each call
// made after a quiet gap and watched frame by frame (camera, dilation), its sound read off the ear when the watch ends.
// The run holds a fixed step (fps, 60 by default): every frame advances the game exactly 1/fps, and every time here is
// that clock, so the measures are the ones a player sees at that frame rate on any machine, however fast it renders.
#include "Domains/Effect/Juice/McpJuiceLive.h"

#include "Camera/PlayerCameraManager.h"
#include "Containers/Ticker.h"
#include "Domains/BlueprintGraph/Behaviour/McpBPRecipeWriter.h"
#include "Domains/Play/McpPlaySession.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "Foundation/Viewport/McpEditorScreenshotSupport.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/Script.h"

namespace McpJuiceLive {
namespace {
constexpr double GapSeconds = 0.7, GiveUpAfter = 900.0;  // real seconds
bool GRunning = false;

struct FRun {
  TWeakObjectPtr<UWorld> World;
  TWeakObjectPtr<AActor> Probe;
  McpJuice::FSpec Spec;
  TArray<FCall> Calls;
  int32 Next = 0;
  bool bWatching = false, bListening = false;
  double Clock = 0, PhaseStart = 0, WatchFor = 0, StartReal = 0, SumSq = 0, Fps = 60;
  int32 Samples = 0, Frames = 0;
  FRotator BaseRot = FRotator::ZeroRotator;
  FVector BaseLoc = FVector::ZeroVector;
  TArray<FVector2D> Trace;  // (seconds after the call, degrees off rest)
  TSharedPtr<FEar, ESPMode::ThreadSafe> Ear;
  FMcpEditorRunHold Hold;
};

APlayerCameraManager *Camera(UWorld &World) {
  APlayerController *Player = World.GetFirstPlayerController();
  return Player ? Player->PlayerCameraManager : nullptr;
}

double Receipt(const AActor &Probe, const TCHAR *Name) {
  double Value = 0;
  McpRecipeSteps::FVars(*Probe.GetClass(), &Probe).Scalar(Name, Value);
  return Value;
}

// The global random stream is the game's too: once a call's watch ends (or the run does), it is seeded afresh, so the
// game is not left drawing the same numbers every run.
void Reseed() { FMath::RandInit(static_cast<int32>(FPlatformTime::Cycles())); }

void Fire(FRun &Run, APlayerCameraManager &Cam) {
  FCall &Call = Run.Calls[Run.Next];
  AActor *Probe = Run.Probe.Get();
  UFunction *Fn = Probe ? Probe->FindFunction(*McpJuice::FunctionOf(Run.Spec.Events[Call.Event])) : nullptr;
  Run.BaseRot = Cam.GetCameraRotation();
  Run.BaseLoc = Cam.GetCameraLocation();
  int32 Rate = 48000;
  Call.HeardFrom = Run.Ear.IsValid() ? Heard(*Run.Ear, Rate) : 0;
  Call.bCalled = Fn != nullptr;
  if (Fn) {
    FMcpScopedParamBlock Params(Fn);
    if (const FDoubleProperty *M = CastField<FDoubleProperty>(Fn->FindPropertyByName(TEXT("Magnitude")))) {
      M->SetPropertyValue_InContainer(Params.Data(), Call.Magnitude);
    }
    if (const FStructProperty *L = CastField<FStructProperty>(Fn->FindPropertyByName(TEXT("Location")))) {
      *L->ContainerPtrToValuePtr<FVector>(Params.Data()) = Run.BaseLoc + Run.BaseRot.Vector() * 100.0;
    }
    // Every call draws the same random numbers: a Perlin shake starts its noise at a random offset, so without this two
    // calls shake along different noise and their sizes compare only within that noise's spread, not by their scales.
    // The shake and the sound draw on the frames after the call too, so the seed holds until the call's watch ends.
    FMath::RandInit(0x5EED);
    Probe->ProcessEvent(Fn, Params.Data());
    using namespace McpJuice::Vars;
    Call.CommandedVolume = Receipt(*Probe, LastVolume);
    Call.CommandedPitch = Receipt(*Probe, LastPitch);
    Call.CommandedShake = Receipt(*Probe, LastShakeScale);
    Call.CommandedHitstop = Receipt(*Probe, LastHitstop);
  }
  Run.WatchFor = FMath::Max(0.8, Call.Model.Hitstop + Run.Spec.Shake.Duration + 0.35);
  Run.Trace.Reset();
  Run.SumSq = 0;
  Run.Samples = 0;
}

// The watch's end: the shake's measures from the trace, the sound's from the ear.
void Close(FRun &Run) {
  FCall &Call = Run.Calls[Run.Next];
  for (const FVector2D &Point : Run.Trace) {
    Call.ShakePeakDeg = FMath::Max(Call.ShakePeakDeg, Point.Y);
  }
  double TailSum = 0;
  int32 Tail = 0;
  for (const FVector2D &Point : Run.Trace) {
    Call.SettledAt = Point.Y > 0.1 * Call.ShakePeakDeg ? Point.X : Call.SettledAt;
    if (Point.X >= Run.WatchFor - 0.1) {
      TailSum += Point.Y;
      ++Tail;
    }
  }
  Call.ShakeEndDeg = Tail > 0 ? TailSum / Tail : 0;
  Call.ShakeRmsDeg = Run.Samples > 0 ? FMath::Sqrt(Run.SumSq / Run.Samples) : 0;
  Call.FrameSeconds = Run.Samples > 0 ? Run.WatchFor / Run.Samples : 0;
  int32 Rate = 48000;
  if (!Run.Ear.IsValid() || Heard(*Run.Ear, Rate) <= Call.HeardFrom) {
    return;
  }
  const TArray<float> After = Copy(*Run.Ear, Call.HeardFrom, FMath::CeilToInt(Rate * Run.WatchFor));
  float Peak = 0.0f;
  for (const float Sample : After) {
    Peak = FMath::Max(Peak, FMath::Abs(Sample));
  }
  Call.Samples = After.Num();
  Call.PeakDb = Peak > 1e-10f ? 20.0 * FMath::LogX(10.0, Peak) : -200.0;
  Call.bHeard = Onset(After, 1e-4f) != INDEX_NONE;
  if (Call.bHeard) {
    // The call's own attack: where it comes within 12 dB of its peak. The first audible sample can be the tail of the
    // call before, or the mixer's start latency before the sound, either of which put silence into the level.
    const int32 Start = Onset(After, 0.25f * Peak);
    // Past the attack, a stretch long enough for YIN down to 80 Hz.
    const int32 From = Start + Rate / 200, Num = Rate / 16;
    const TArray<float> Body(After.GetData() + FMath::Min(From, After.Num()), FMath::Clamp(After.Num() - From, 0, Num));
    Call.LevelDb = LevelDb(Body);
    Call.PitchHz = Pitch(Body, Rate, 80.0, 4000.0);
  }
}

// One frame; true while the run goes on.
bool Advance(FRun &Run, double Dt) {
  UWorld *World = Run.World.Get();
  APlayerCameraManager *Cam = World ? Camera(*World) : nullptr;
  if (!Cam || !Run.Probe.IsValid() || FPlatformTime::Seconds() - Run.StartReal > GiveUpAfter) {
    return false;
  }
  Run.Clock += Dt;
  if (Run.Ear.IsValid()) {
    Listen(*Run.Ear, Dt);
  }
  const double Now = Run.Clock;
  if (!Run.bWatching) {
    if (Now - Run.PhaseStart < GapSeconds) {
      return true;
    }
    if (Run.Next >= Run.Calls.Num()) {
      return false;
    }
    Fire(Run, *Cam);
    Run.bWatching = true;
    Run.PhaseStart = Now;
    return true;
  }
  FCall &Call = Run.Calls[Run.Next];
  const double Off = FMath::RadiansToDegrees(Cam->GetCameraRotation().Quaternion().AngularDistance(Run.BaseRot.Quaternion()));
  Call.ShakePeakCm = FMath::Max(Call.ShakePeakCm, FVector::Dist(Cam->GetCameraLocation(), Run.BaseLoc));
  Run.Trace.Emplace(Now - Run.PhaseStart, Off);
  Run.SumSq += Off * Off;
  ++Run.Samples;
  ++Run.Frames;
  Call.PausedFor += UGameplayStatics::GetGlobalTimeDilation(World) < 0.999f ? Dt : 0.0;
  if (Now - Run.PhaseStart >= Run.WatchFor) {
    Close(Run);
    Reseed();
    ++Run.Next;
    Run.bWatching = false;
    Run.PhaseStart = Now;
  }
  return true;
}

void Finish(UEngineWireSubsystem *Bridge, FRun &Run, const FString &RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  Reseed();
  UWorld *World = Run.World.Get();
  if (World && Run.Ear.IsValid()) {
    CloseEar(*World, Run.Ear.ToSharedRef());
  }
  if (AActor *Probe = Run.Probe.Get()) {
    Probe->Destroy();
  }
  EndEditorRunForMcp(Run.Hold);
  GRunning = false;
  if (!Bridge) {
    return;
  }
  // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal, change
  // watch, undo block, journal), which a reply sent straight from here would skip.
  if (Run.Next < Run.Calls.Num()) {
    const FString Message = FString::Printf(TEXT("The run stopped after %d of %d calls: Play ended, the probe went or time ran out."), Run.Next, Run.Calls.Num());
    Bridge->RunLatentReply(RequestId, TEXT("manage_effect measure_juice"), [Bridge, Socket, RequestId, Message]() {
      Bridge->SendAutomationError(Socket, RequestId, Message, TEXT("RUN_INTERRUPTED"));
    });
    return;
  }
  const TSharedPtr<FJsonObject> Result = Judge(Run.Spec, Run.Calls, Run.bListening);
  Result->SetNumberField(TEXT("frames"), Run.Frames);
  Result->SetNumberField(TEXT("fps"), Run.Fps);
  Result->SetNumberField(TEXT("seconds"), FMath::RoundToDouble((FPlatformTime::Seconds() - Run.StartReal) * 100.0) / 100.0);
  const FString Message = FString::Printf(TEXT("Juice measured in Play: %d call(s), %s."), Run.Calls.Num(), *GetJsonStringField(Result, TEXT("verdict")));
  Bridge->RunLatentReply(RequestId, TEXT("manage_effect measure_juice"), [Bridge, Socket, RequestId, Message, Result]() {
    Bridge->SendAutomationResponse(Socket, RequestId, true, Message, Result);
  });
}
} // namespace

bool Handle(UEngineWireSubsystem &Bridge, const FString &RequestId, const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FMcpBridgeWebSocket> Socket) {
  const auto Refuse = [&](const TCHAR *Code, const FString &Message) {
    Bridge.SendAutomationError(Socket, RequestId, Message, Code);
    return true;
  };
  UWorld *World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
  if (!World) {
    return Refuse(TEXT("PIE_NOT_RUNNING"), TEXT("No game is running: start one with control_editor play, then measure."));
  }
  if (GRunning) {
    return Refuse(TEXT("MEASURE_RUNNING"), TEXT("A juice measurement is already running: wait for its reply."));
  }
  if (!McpPlaySession::StartedByMcp(World) || World->IsPaused()) {
    return Refuse(TEXT("PLAY_NOT_STARTED_BY_MCP"), TEXT("The running game was not started through this server, or is paused: start Play with control_editor play."));
  }
  const FString Path = GetJsonStringField(Payload, TEXT("blueprintPath"));
  const UBlueprint *Blueprint = Path.IsEmpty() ? nullptr : LoadObject<UBlueprint>(nullptr, *Path);
  UClass *Class = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
  TSharedPtr<FRun> Run = MakeShared<FRun>();
  if (!Class || !McpJuice::ReadClass(*Class, Run->Spec)) {
    return Refuse(TEXT("NOT_FOUND"), TEXT("blueprintPath names no Blueprint holding a juice bundle (write one with compile_juice)."));
  }
  APlayerCameraManager *Cam = Camera(*World);
  if (!Cam) {
    return Refuse(TEXT("NO_CAMERA"), TEXT("The running game has no player camera to measure the shake through."));
  }
  TArray<double> Magnitudes;
  for (const TSharedPtr<FJsonValue> &Value : Payload->HasTypedField<EJson::Array>(TEXT("magnitudes")) ? Payload->GetArrayField(TEXT("magnitudes")) : TArray<TSharedPtr<FJsonValue>>()) {
    Magnitudes.Add(FMath::Clamp(Value->AsNumber(), 0.0, 1.0));
  }
  Magnitudes = Magnitudes.Num() > 0 ? Magnitudes : TArray<double>{0.25, 0.5, 1.0};
  const TArray<FString> Only = McpGetStringListField(Payload, TEXT("events"), TEXT(""));
  for (int32 Event = 0; Event < Run->Spec.Events.Num(); ++Event) {
    for (const double M : Only.Num() == 0 || Only.Contains(Run->Spec.Events[Event].Name) ? Magnitudes : TArray<double>()) {
      FCall &Call = Run->Calls.AddDefaulted_GetRef();
      Call.Event = Event;
      Call.Magnitude = M;
      Call.Model = McpJuice::Model(Run->Spec, Run->Spec.Events[Event], M);
    }
  }
  if (Run->Calls.Num() == 0 || Run->Calls.Num() > 16) {
    return Refuse(TEXT("INVALID_ARGUMENT"), TEXT("events and magnitudes make 1 to 16 calls (events names the bundle's own events)."));
  }
  FActorSpawnParameters Params;
  Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  Run->Probe = World->SpawnActor<AActor>(Class, Cam->GetCameraLocation() + Cam->GetCameraRotation().Vector() * 200.0, FRotator::ZeroRotator, Params);
  if (!Run->Probe.IsValid()) {
    return Refuse(TEXT("SPAWN_FAILED"), TEXT("The juice class could not be spawned in the running game."));
  }
  Run->World = World;
  Run->Ear = OpenEar(*World, Run->bListening);
  Run->StartReal = FPlatformTime::Seconds();
  Run->Hold = BeginEditorRunForMcp();
  Run->Fps = Payload->HasTypedField<EJson::Number>(TEXT("fps")) ? FMath::Clamp(Payload->GetNumberField(TEXT("fps")), 10.0, 240.0) : 60.0;
  HoldFixedStepForMcp(Run->Hold, Run->Fps);
  GRunning = true;
  TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
  FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakBridge, Run, RequestId, Socket](float Dt) -> bool {
    if (WeakBridge.IsValid() && Advance(*Run, Dt)) {
      return true;
    }
    Finish(WeakBridge.Get(), *Run, RequestId, Socket);
    return false;
  }), 0.0f);
  return true;
}
} // namespace McpJuiceLive
