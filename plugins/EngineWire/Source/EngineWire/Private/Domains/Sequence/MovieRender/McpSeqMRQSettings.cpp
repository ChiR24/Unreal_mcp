#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MOVIE_RENDER_PIPELINE

#include "Domains/Sequence/MovieRender/McpSeqMRQInternal.h"
#include "Domains/Sequence/MovieRender/McpSeqMRQResourceLimits.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "EngineWireSubsystem.h"
#include "MoviePipelineAntiAliasingSetting.h"
#include "MoviePipelineConsoleVariableSetting.h"
#include MCP_MOVIE_PIPELINE_CONFIG_HEADER
#include "MoviePipelineQueue.h"
#include "MoviePipelineQueueSubsystem.h"
#include "String/LexFromString.h"

namespace McpSequenceMovieRender {
namespace {
const TSharedPtr<FJsonObject> *SettingsObject(
    const TSharedPtr<FJsonObject> &Payload) {
  const TSharedPtr<FJsonObject> *Settings = nullptr;
  return Payload.IsValid() && Payload->TryGetObjectField(TEXT("settings"), Settings)
             ? Settings
             : nullptr;
}

bool TryGetIntEither(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Name,
                     int32 &Out) {
  if (Payload.IsValid() && Payload->TryGetNumberField(Name, Out))
    return true;
  if (const TSharedPtr<FJsonObject> *Settings = SettingsObject(Payload))
    return Settings->IsValid() && (*Settings)->TryGetNumberField(Name, Out);
  return false;
}

bool TryGetStringEither(const TSharedPtr<FJsonObject> &Payload, const TCHAR *Name,
                        FString &Out) {
  if (Payload.IsValid() && Payload->TryGetStringField(Name, Out) &&
      !Out.IsEmpty())
    return true;
  if (const TSharedPtr<FJsonObject> *Settings = SettingsObject(Payload))
    return Settings->IsValid() && (*Settings)->TryGetStringField(Name, Out) &&
           !Out.IsEmpty();
  return false;
}

bool ParseAAMethod(const FString &Name, EAntiAliasingMethod &Out) {
  const FString Lower = Name.ToLower();
  if (Lower == TEXT("none")) Out = AAM_None;
  else if (Lower == TEXT("fxaa")) Out = AAM_FXAA;
  else if (Lower == TEXT("taa") || Lower == TEXT("temporal"))
    Out = AAM_TemporalAA;
  else if (Lower == TEXT("msaa")) Out = AAM_MSAA;
  else if (Lower == TEXT("tsr")) Out = AAM_TSR;
#if MCP_HAS_SMAA
  else if (Lower == TEXT("smaa")) Out = AAM_SMAA;
#endif
  else return false;
  return true;
}

bool JsonToFloat(const TSharedPtr<FJsonValue> &Value, float &Out) {
  if (!Value.IsValid())
    return false;
  if (Value->Type == EJson::Number) {
    Out = static_cast<float>(Value->AsNumber());
    return true;
  }
  if (Value->Type == EJson::String) {
    return LexTryParseString(Out, *Value->AsString()) &&
           FMath::IsFinite(Out);
  }
  if (Value->Type == EJson::Boolean) {
    Out = Value->AsBool() ? 1.0f : 0.0f;
    return true;
  }
  return false;
}
}

bool HandleConfigureAntiAliasing(UEngineWireSubsystem *Subsystem,
                                 const FString &RequestId,
                                 const TSharedPtr<FJsonObject> &Payload,
                                 TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueue *Queue = nullptr;
  UMoviePipelineExecutorJob *Job =
      ResolveRequestJob(Subsystem, RequestId, Socket, Payload, Queue);
  if (!Job)
    return true;
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, Message, Code);
  if (!Config)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  int32 SpatialSamples = 0;
  const bool bHasSpatial =
      TryGetIntEither(Payload, TEXT("spatialSampleCount"), SpatialSamples);
  int32 TemporalSamples = 0;
  const bool bHasTemporal =
      TryGetIntEither(Payload, TEXT("temporalSampleCount"), TemporalSamples);
  if ((bHasSpatial && SpatialSamples < 1) ||
      (bHasTemporal && TemporalSamples < 1))
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("MRQ sample counts must be positive."),
                     TEXT("INVALID_AA_SAMPLES")),
           true;
  UMoviePipelineAntiAliasingSetting *ExistingAA = Cast<UMoviePipelineAntiAliasingSetting>(
      Config->FindSettingByClass(UMoviePipelineAntiAliasingSetting::StaticClass(), true));
  const int32 EffectiveSpatial =
      bHasSpatial ? SpatialSamples
                  : ExistingAA ? ExistingAA->SpatialSampleCount : 1;
  const int32 EffectiveTemporal =
      bHasTemporal ? TemporalSamples
                   : ExistingAA ? ExistingAA->TemporalSampleCount : 1;
  if (!ValidateSampleResourceLimits(
          EffectiveSpatial, EffectiveTemporal, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  FString Method;
  EAntiAliasingMethod ParsedMethod = AAM_None;
  const bool bHasMethod =
      TryGetStringEither(Payload, TEXT("antiAliasingMethod"), Method) ||
      TryGetStringEither(Payload, TEXT("method"), Method);
  if (bHasMethod && !ParseAAMethod(Method, ParsedMethod))
    return SendError(Subsystem, RequestId, Socket,
                     FString::Printf(TEXT("Unsupported anti-aliasing method: %s"),
                                     *Method),
                     TEXT("INVALID_AA_METHOD")),
           true;
  // One undo step for the edit: Modify ran with no transaction open, so undo reverted the edit before this one.
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Configure Anti-Aliasing")), EMcpMutationDurability::EditorStateOnly,
                                          {Job, Config});
  UMoviePipelineAntiAliasingSetting *AA = Cast<UMoviePipelineAntiAliasingSetting>(
      Config->FindOrAddSettingByClass(UMoviePipelineAntiAliasingSetting::StaticClass(), true));
  if (!AA)
    return Transaction.Cancel(), SendError(Subsystem, RequestId, Socket,
                     TEXT("MRQ anti-aliasing setting is unavailable."),
                     TEXT("MRQ_AA_UNAVAILABLE")),
           true;

  AA->Modify();
  if (bHasSpatial)
    AA->SpatialSampleCount = SpatialSamples;
  if (bHasTemporal)
    AA->TemporalSampleCount = TemporalSamples;
  if (bHasMethod) {
    AA->bOverrideAntiAliasing = true;
    AA->AntiAliasingMethod = ParsedMethod;
  }
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  TSharedPtr<FJsonObject> Result = BuildJobResult(Job, Queue);
  Transaction.DescribeInto(Result);
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    TEXT("MRQ anti-aliasing configured."), Result);
  return true;
}

// consoleVariables as flat names ("r.MotionBlurQuality": 2) or nested by their dotted parts
// ({"r": {"Shadow": {"Quality": 3}}}): each leaf number is one variable, named by its path joined with dots.
static bool CollectConsoleVariables(const TSharedPtr<FJsonObject> &Object, const FString &Prefix, int32 Depth,
                             TMap<FString, float> &Out, FString &OutBadName) {
  for (const auto &Entry : Object->Values) {
    const FString Name = Prefix.IsEmpty() ? FString(*Entry.Key).TrimStartAndEnd() : Prefix + TEXT(".") + Entry.Key;
    const TSharedPtr<FJsonObject> *Nested = nullptr;
    if (Depth < 8 && Entry.Value.IsValid() && Entry.Value->TryGetObject(Nested) && Nested && Nested->IsValid()) {
      if (!CollectConsoleVariables(*Nested, Name, Depth + 1, Out, OutBadName))
        return false;
      continue;
    }
    float Value = 0.0f;
    if (FString(*Entry.Key).TrimStartAndEnd().IsEmpty() || !JsonToFloat(Entry.Value, Value) || !FMath::IsFinite(Value))
      return OutBadName = Name, false;
    Out.Add(Name, Value);
  }
  return true;
}

bool HandleConfigureConsoleVariables(UEngineWireSubsystem *Subsystem,
                                     const FString &RequestId,
                                     const TSharedPtr<FJsonObject> &Payload,
                                     TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Message, Code;
  UMoviePipelineQueue *Queue = nullptr;
  UMoviePipelineExecutorJob *Job =
      ResolveRequestJob(Subsystem, RequestId, Socket, Payload, Queue);
  if (!Job)
    return true;
  MCP_MOVIE_PIPELINE_CONFIG_CLASS *Config = ResolveConfig(Job, Message, Code);
  if (!Config)
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  const TSharedPtr<FJsonObject> *Object = nullptr;
  if (!Payload->TryGetObjectField(TEXT("consoleVariables"), Object))
    return SendError(Subsystem, RequestId, Socket,
                     TEXT("configure_console_variables requires consoleVariables."),
                     TEXT("INVALID_CONSOLE_VARIABLES")),
           true;
  TMap<FString, float> ParsedValues;
  UMoviePipelineConsoleVariableSetting *ExistingCVars =
      Cast<UMoviePipelineConsoleVariableSetting>(
          Config->FindSettingByClass(
              UMoviePipelineConsoleVariableSetting::StaticClass(), true));
  if (!ReadAllowedConsoleVariables(ExistingCVars, ParsedValues, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  FString BadName;
  if (!CollectConsoleVariables(*Object, FString(), 0, ParsedValues, BadName))
    return SendError(Subsystem, RequestId, Socket,
                     FString::Printf(TEXT("Invalid CVar value for %s."), *BadName),
                     TEXT("INVALID_CONSOLE_VARIABLE")),
           true;
  if (!ValidateConsoleVariableResourceLimits(ParsedValues, Message, Code))
    return SendError(Subsystem, RequestId, Socket, Message, Code), true;
  // One undo step for the edit: Modify ran with no transaction open, so undo reverted the edit before this one.
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Configure Console Variables")), EMcpMutationDurability::EditorStateOnly,
                                          {Job, Config});
  UMoviePipelineConsoleVariableSetting *CVars =
      ExistingCVars ? ExistingCVars
                    : Cast<UMoviePipelineConsoleVariableSetting>(
                          Config->FindOrAddSettingByClass(
                              UMoviePipelineConsoleVariableSetting::StaticClass(),
                              true));
  if (!CVars)
    return Transaction.Cancel(), SendError(Subsystem, RequestId, Socket,
                     TEXT("MRQ console-variable setting is unavailable."),
                     TEXT("MRQ_CVAR_UNAVAILABLE")),
           true;
  CVars->Modify();
  for (const TPair<FString, float> &Entry : ParsedValues)
#if MCP_HAS_MRQ_ADD_OR_UPDATE_CONSOLE_VARIABLE
    CVars->AddOrUpdateConsoleVariable(Entry.Key, Entry.Value);
#else
    CVars->ConsoleVariables.Add(Entry.Key, Entry.Value);
#endif
  MCP_SET_MOVIE_PIPELINE_QUEUE_DIRTY(Queue, true);
  TSharedPtr<FJsonObject> Result = BuildJobResult(Job, Queue);
  Transaction.DescribeInto(Result);
  Result->SetNumberField(TEXT("consoleVariableCount"), ParsedValues.Num());
  Subsystem->SendAutomationResponse(Socket, RequestId, true,
                                    TEXT("MRQ console variables configured."),
                                    Result);
  return true;
}

}

#endif
