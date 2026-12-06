// Copyright (c) 2025 EngineWire Contributors
// measure_juice's judgement (McpJuiceLive.h). Rules, each over an event's calls:
//   shake: every call that shakes turns the camera, and the shake's RMS turn grows as its commanded scale (trauma
//     squared): over the event's strongest call, measured and commanded ratios within a factor of 1.5;
//   settle: the camera is back at rest when the watch ends (its last tenth of a second under a tenth of the peak);
//   pause: the world's dilation stays below 1 for the commanded hit pause, within two frames, and not at all without one;
//   heard: a call with a sound and a volume above 0 is heard on the main submix;
//   loudness: the level of each heard call against the event's loudest is 20 log10 of their commanded volumes' ratio,
//     within 1.5 dB;
//   pitch: the measured fundamental over the commanded pitch is the same sound's pitch on every call, within 3%, and
//     the commanded pitch lies in the model's band.
#include "Domains/Effect/Juice/McpJuiceLive.h"

#include "Foundation/BridgeHelpers/Responses/McpRuleJudge.h"

namespace McpJuiceLive {
namespace {
double Round(double Value, double Steps) { return FMath::RoundToDouble(Value * Steps) / Steps; }

TSharedPtr<FJsonObject> Row(const McpJuice::FSpec &Spec, const FCall &Call) {
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  Out->SetStringField(TEXT("event"), Spec.Events[Call.Event].Name);
  Out->SetNumberField(TEXT("magnitude"), Call.Magnitude);
  Out->SetNumberField(TEXT("commandedShake"), Round(Call.CommandedShake, 1000));
  Out->SetNumberField(TEXT("shakePeakDeg"), Round(Call.ShakePeakDeg, 1000));
  Out->SetNumberField(TEXT("shakeRmsDeg"), Round(Call.ShakeRmsDeg, 1000));
  Out->SetNumberField(TEXT("shakeEndDeg"), Round(Call.ShakeEndDeg, 1000));
  Out->SetNumberField(TEXT("shakePeakCm"), Round(Call.ShakePeakCm, 100));
  Out->SetNumberField(TEXT("settledAt"), Round(Call.SettledAt, 1000));
  Out->SetNumberField(TEXT("commandedHitstop"), Round(Call.CommandedHitstop, 1000));
  Out->SetNumberField(TEXT("pausedFor"), Round(Call.PausedFor, 1000));
  Out->SetNumberField(TEXT("frameSeconds"), Round(Call.FrameSeconds, 1000));
  Out->SetNumberField(TEXT("commandedVolume"), Round(Call.CommandedVolume, 1000));
  Out->SetNumberField(TEXT("commandedPitch"), Round(Call.CommandedPitch, 1000));
  Out->SetBoolField(TEXT("heard"), Call.bHeard);
  Out->SetNumberField(TEXT("samples"), Call.Samples);
  Out->SetNumberField(TEXT("peakDb"), Round(Call.PeakDb, 100));
  if (Call.bHeard) {
    Out->SetNumberField(TEXT("levelDb"), Round(Call.LevelDb, 100));
    Out->SetNumberField(TEXT("pitchHz"), Round(Call.PitchHz, 10));
  }
  return Out;
}
} // namespace

TSharedPtr<FJsonObject> Judge(const McpJuice::FSpec &Spec, const TArray<FCall> &Calls, bool bListening) {
  FMcpRuleJudge J;
  TArray<TSharedPtr<FJsonValue>> Rows;
  int32 Undecided = 0;
  for (int32 Event = 0; Event < Spec.Events.Num(); ++Event) {
    const McpJuice::FEvent &E = Spec.Events[Event];
    const FCall *Strongest = nullptr, *Loudest = nullptr;
    TArray<double> Bases;
    for (const FCall &Call : Calls) {
      if (Call.Event != Event) {
        continue;
      }
      Strongest = Call.CommandedShake > 0 && (!Strongest || Call.CommandedShake > Strongest->CommandedShake) ? &Call : Strongest;
      Loudest = Call.bHeard && Call.CommandedVolume > 0 && (!Loudest || Call.CommandedVolume > Loudest->CommandedVolume) ? &Call : Loudest;
    }
    for (const FCall &Call : Calls) {
      if (Call.Event != Event) {
        continue;
      }
      Rows.Add(MakeShared<FJsonValueObject>(Row(Spec, Call)));
      const FString At = FString::Printf(TEXT("%s at magnitude %.2f"), *E.Name, Call.Magnitude);
      // A probe without the event's function ran nothing, so nothing else of the call is judged.
      J(TEXT("called"), Call.bCalled, FString::Printf(TEXT("%s: the probe has no %s, so nothing was called"), *At, *McpJuice::FunctionOf(E)));
      if (!Call.bCalled) {
        continue;
      }
      if (Call.CommandedShake > 0 && !Spec.ShakeClass.IsEmpty()) {
        J(TEXT("shake"), Call.ShakeRmsDeg > 1e-3, At + TEXT(": the camera did not turn"));
        if (Strongest && Strongest != &Call && Strongest->ShakeRmsDeg > 1e-3 && Call.ShakeRmsDeg > 1e-3) {
          const double Measured = Call.ShakeRmsDeg / Strongest->ShakeRmsDeg, Commanded = Call.CommandedShake / Strongest->CommandedShake;
          J(TEXT("shake"), FMath::Abs(FMath::Loge(Measured / Commanded)) <= FMath::Loge(1.5),
            FString::Printf(TEXT("%s: the shake turned %.2f of the strongest call's, its scale is %.2f of it"), *At, Measured, Commanded));
        }
        J(TEXT("settle"), Call.ShakeEndDeg <= 0.1 * Call.ShakePeakDeg + 0.01,
          FString::Printf(TEXT("%s: %.3f degrees off rest at the end (peak %.3f)"), *At, Call.ShakeEndDeg, Call.ShakePeakDeg));
      }
      const double Frames = FMath::Max(2.0 * Call.FrameSeconds, 0.034);
      J(TEXT("pause"), Call.Model.bFreeze ? FMath::Abs(Call.PausedFor - Call.CommandedHitstop) <= Frames : Call.PausedFor <= Frames,
        FString::Printf(TEXT("%s: the world stayed slowed %.3f s, the pause is %.3f s"), *At, Call.PausedFor, Call.Model.bFreeze ? Call.CommandedHitstop : 0.0));
      if (E.Sound.IsEmpty() || Call.CommandedVolume <= 0) {
        continue;
      }
      if (!bListening) {
        ++Undecided;
        continue;
      }
      J(TEXT("heard"), Call.bHeard, Call.Samples == 0 ? At + TEXT(": the main submix mixed nothing while it played") :
                                     FString::Printf(TEXT("%s: the main submix stayed silent (%d samples, peak %.1f dB)"), *At, Call.Samples, Call.PeakDb));
      J(TEXT("pitch"), Call.CommandedPitch >= Call.Model.PitchLow - 1e-4 && Call.CommandedPitch <= Call.Model.PitchHigh + 1e-4,
        FString::Printf(TEXT("%s: pitch %.3f commanded outside its band %.3f to %.3f"), *At, Call.CommandedPitch, Call.Model.PitchLow, Call.Model.PitchHigh));
      if (Call.bHeard && Loudest && Loudest != &Call) {
        const double Expected = 20.0 * FMath::LogX(10.0, Call.CommandedVolume / Loudest->CommandedVolume), Measured = Call.LevelDb - Loudest->LevelDb;
        J(TEXT("loudness"), FMath::Abs(Measured - Expected) <= 1.5, FString::Printf(TEXT("%s: %.1f dB under the loudest call, the volumes say %.1f"), *At, -Measured, -Expected));
      }
      if (Call.bHeard && Call.PitchHz > 0 && Call.CommandedPitch > 0) {
        Bases.Add(Call.PitchHz / Call.CommandedPitch);
      }
    }
    if (Bases.Num() >= 2) {
      double Low = Bases[0], High = Bases[0], Sum = 0;
      for (const double Base : Bases) {
        Low = FMath::Min(Low, Base);
        High = FMath::Max(High, Base);
        Sum += Base;
      }
      J(TEXT("pitch"), (High - Low) <= 0.03 * Sum / Bases.Num(),
        FString::Printf(TEXT("%s: the heard pitch over the commanded one runs %.1f to %.1f Hz, not one sound's pitch"), *E.Name, Low, High));
    }
  }
  const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
  J.WriteInto(Out, {TEXT("shake"), TEXT("settle"), TEXT("pause"), TEXT("heard"), TEXT("loudness"), TEXT("pitch")});
  Out->SetStringField(TEXT("verdict"), J.Failed() > 0 ? TEXT("fail") : Undecided > 0 || Calls.Num() == 0 ? TEXT("inconclusive") : TEXT("pass"));
  Out->SetBoolField(TEXT("listening"), bListening);
  Out->SetArrayField(TEXT("calls"), Rows);
  return Out;
}
} // namespace McpJuiceLive
