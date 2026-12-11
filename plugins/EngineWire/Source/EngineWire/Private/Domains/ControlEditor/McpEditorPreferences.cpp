#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Core/Security/McpCodeRunningCalls.h"
#include "Domains/ControlEditor/McpEditorSupport.h"

#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/Render/McpConsoleVariableWrite.h"
#include "UObject/UnrealType.h"
#include "EditorModeManager.h"
#include "EngineWireSettings.h"
#include "Foundation/BridgeHelpers/Security/McpExternalCommandSettings.h"

namespace {
// Editor Preferences and Project Settings live on config-backed UObject CDOs
// (UEditorPerformanceSettings, ULevelEditorPlaySettings, ...), never on console
// variables. set_preferences took a `category` and then ignored it, so the only
// things it could ever set were CVars that happen to share a name with a
// preference -- everything a caller would recognise from Editor Preferences
// answered PREFERENCES_NOT_APPLIED. Chief among them
// bThrottleCPUWhenNotForeground, which leaves the editor at ~3 fps whenever it
// is not the foreground window and makes any timing-sensitive automation
// (driving PIE, sampling a jump arc) impossible to run without stealing the
// person's focus.
UObject *ResolveSettingsObjectForMcp(const FString &Category) {
  if (Category.IsEmpty()) {
    return nullptr;
  }
  const FString Candidates[] = {Category, FString(TEXT("U")) + Category,
                                Category + TEXT("Settings"),
                                FString(TEXT("U")) + Category + TEXT("Settings")};
  for (const FString &Name : Candidates) {
    UClass *SettingsClass = McpFindTypeQuiet(Name);
    // The plugin's own settings: a write here could switch its token auth off.
    if (SettingsClass && SettingsClass->HasAnyClassFlags(CLASS_Config) &&
        !UEngineWireSettings::IsAutomationTarget(Category, SettingsClass)) {
      return SettingsClass->GetDefaultObject();
    }
  }
  return nullptr;
}

// One preference by reflection. Booleans come off the JSON directly; everything
// else goes through the property's own text import, so numbers, enums, names,
// structs and arrays all work without a branch per type. The write is saved to
// the settings ini and announced with PostEditChangeProperty so whatever reads
// it each frame picks the new value up without an editor restart.
bool ApplySettingsPropertyForMcp(UObject *Settings, const FString &Name,
                                 const TSharedPtr<FJsonValue> &Value) {
  if (!Settings || !Value.IsValid()) {
    return false;
  }
  FProperty *Prop = Settings->GetClass()->FindPropertyByName(FName(*Name));
  if (!Prop) {
    return false;
  }
  void *Address = Prop->ContainerPtrToValuePtr<void>(Settings);
  bool BoolVal = false;
  if (FBoolProperty *BoolProp = CastField<FBoolProperty>(Prop)) {
    if (!Value->TryGetBool(BoolVal)) {
      return false;
    }
    BoolProp->SetPropertyValue(Address, BoolVal);
  } else {
    FString Text;
    double NumVal = 0.0;
    if (!McpHandlerUtils::TryGetJsonValueString(Value, Text)) {
      if (!Value->TryGetNumber(NumVal)) {
        return false;
      }
      Text = LexToString(NumVal);
    }
    // The encoder settings that become a launched process take only what McpExternalCommandSettings allows.
    FString Why;
    if (!McpExternalCommandSettings::PermitsWrite(Settings->GetClass()->GetPathName(), Name, Text, Why)) {
      return false;
    }
    if (MCP_PROPERTY_IMPORT_TEXT(Prop, *Text, Address, Settings, PPF_None) == nullptr) {
      return false;
    }
  }
  FPropertyChangedEvent Changed(Prop, EPropertyChangeType::ValueSet);
  Settings->PostEditChangeProperty(Changed);
  Settings->SaveConfig();
  return true;
}
} // namespace

bool UEngineWireSubsystem::HandleControlEditorSetPreferences(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  TArray<FString> AppliedSettings;
  TArray<FString> FailedSettings;
  FString Category;
  Payload->TryGetStringField(TEXT("category"), Category);

  UObject* SettingsObject = ResolveSettingsObjectForMcp(Category);
  FString RefusedCode;

  const TSharedPtr<FJsonObject>* PrefsPtr = nullptr;
  if (Payload->TryGetObjectField(TEXT("preferences"), PrefsPtr) && PrefsPtr && (*PrefsPtr).IsValid()) {
    for (const auto& Pair : (*PrefsPtr)->Values) {
      const FString PreferenceName(*Pair.Key);
      // Python's settings and the console variables a remote app may not set: McpCodeRunningCalls.
      FString Why;
      if (McpCodeRunningCalls::RefuseSetting(SettingsObject ? SettingsObject->GetClass()->GetPathName() : FString(), PreferenceName, Why, RefusedCode)) {
        FailedSettings.Add(FString::Printf(TEXT("%s (%s)"), *PreferenceName, *Why));
        continue;
      }
      // Try to set via console variable first
      IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(*PreferenceName);
      if (CVar) {
        FString Value;
        double NumVal = 0.0;
        bool BoolVal = false;
        bool bHasValue = McpHandlerUtils::TryGetJsonValueString(Pair.Value, Value);
        if (!bHasValue && Pair.Value->TryGetNumber(NumVal)) {
          Value = FString::SanitizeFloat(NumVal);
          bHasValue = true;
        } else if (!bHasValue && Pair.Value->TryGetBool(BoolVal)) {
          Value = BoolVal ? TEXT("1") : TEXT("0");
          bHasValue = true;
        }
        // Set as the console does and read back: a value a higher-priority source held was listed as applied.
        const FString NotTaken = bHasValue ? McpSetConsoleVariable(*CVar, Value) : FString(TEXT("not a string, number or bool"));
        if (NotTaken.IsEmpty()) {
          AppliedSettings.Add(PreferenceName);
        } else {
          FailedSettings.Add(FString::Printf(TEXT("%s (%s)"), *PreferenceName, *NotTaken));
        }
      } else if (Category.Equals(TEXT("LevelEditor"), ESearchCase::IgnoreCase) && PreferenceName.Equals(TEXT("RealtimeAudio"), ESearchCase::IgnoreCase)) {
        bool BoolVal;
        if (Pair.Value->TryGetBool(BoolVal)) {
          GEditor->MuteRealTimeAudio(!BoolVal);
          AppliedSettings.Add(PreferenceName);
        } else {
          FailedSettings.Add(PreferenceName);
        }
      } else if (ApplySettingsPropertyForMcp(SettingsObject, PreferenceName, Pair.Value)) {
        AppliedSettings.Add(PreferenceName);
      } else {
        FailedSettings.Add(PreferenceName);
      }
    }
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  if (SettingsObject) {
    Resp->SetStringField(TEXT("settingsClass"), SettingsObject->GetClass()->GetName());
  } else if (!Category.IsEmpty()) {
    Resp->SetStringField(TEXT("settingsClass"), FString());
  }
  const bool bAnyPreferenceApplied = AppliedSettings.Num() > 0;
  const bool bPreferencesUpdated = bAnyPreferenceApplied && FailedSettings.Num() == 0;
  Resp->SetBoolField(TEXT("success"), bPreferencesUpdated);
  Resp->SetNumberField(TEXT("appliedCount"), AppliedSettings.Num());

  if (AppliedSettings.Num() > 0) {
    TArray<TSharedPtr<FJsonValue>> AppliedArray = McpHandlerUtils::ToJsonStringArray(AppliedSettings);
    Resp->SetArrayField(TEXT("applied"), AppliedArray);
  }

  if (FailedSettings.Num() > 0) {
    TArray<TSharedPtr<FJsonValue>> FailedArray = McpHandlerUtils::ToJsonStringArray(FailedSettings);
    Resp->SetArrayField(TEXT("failed"), FailedArray);
  }

  FString ResponseMessage = TEXT("Preferences updated");
  if (!bPreferencesUpdated) {
    // Name the keys that were not applied, and say whether the
    // category resolved at all -- an unrecognised category is the difference
    // between "that property does not exist" and "I never looked".
    const FString CategoryHint =
        Category.IsEmpty()
            ? FString(TEXT("; pass category to reach an Editor Preferences or Project Settings class"))
            : (SettingsObject
                   ? FString()
                   : FString::Printf(TEXT("; category '%s' did not resolve to a config class"), *Category));
    ResponseMessage = FString::Printf(TEXT("%s (not applied: %s%s)"),
                                      bAnyPreferenceApplied ? TEXT("Preferences partially updated") : TEXT("No preferences updated"),
                                      *FString::Join(FailedSettings, TEXT(", ")), *CategoryHint);
  }
  const FString ResponseErrorCode = bPreferencesUpdated
      ? FString()
      : (bAnyPreferenceApplied ? FString(TEXT("PREFERENCES_PARTIALLY_APPLIED"))
         : !RefusedCode.IsEmpty() ? RefusedCode : FString(TEXT("PREFERENCES_NOT_APPLIED")));
  SendAutomationResponse(Socket, RequestId, bPreferencesUpdated,
                         ResponseMessage, Resp, ResponseErrorCode);
  return true;
}
bool UEngineWireSubsystem::HandleControlEditorSetEditorMode(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  FString Mode;
  if (!McpReadRequiredField(this, Socket, RequestId, Payload, TEXT("mode"), Mode))
    return true;

  if (!IsSafeConsoleArgumentToken(Mode)) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("Invalid editor mode"), nullptr);
    return true;
  }

  // The "mode <X>" console command only sets grid and snap options; it never
  // switched editor modes, yet this reported "Editor mode set" for any token.
  // Activate the mode by its id and check that it is active. EM_Placement is
  // the builtin symbol whose id is PLACEMENT; a bare name such as landscape is
  // tried as EM_Landscape too.
  FEditorModeID ModeId(Mode.Equals(TEXT("EM_Placement"), ESearchCase::IgnoreCase) ? TEXT("PLACEMENT") : *Mode);
  FEditorModeTools &ModeTools = GLevelEditorModeTools();
  ModeTools.ActivateMode(ModeId);
  if (!ModeTools.IsModeActive(ModeId) && !Mode.StartsWith(TEXT("EM_"), ESearchCase::IgnoreCase)) {
    ModeId = FEditorModeID(*(TEXT("EM_") + Mode));
    ModeTools.ActivateMode(ModeId);
  }
  if (!ModeTools.IsModeActive(ModeId)) {
    SendAutomationError(Socket, RequestId,
        FString::Printf(TEXT("Editor mode '%s' is not active after activation; it is not a registered mode id "
                             "(for example EM_Default, EM_Landscape, EM_Foliage, EM_MeshPaint)"), *Mode),
        TEXT("MODE_NOT_ACTIVATED"));
    return true;
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetStringField(TEXT("mode"), ModeId.ToString());
  SendAutomationResponse(Socket, RequestId, true,
                         FString::Printf(TEXT("Editor mode set to %s"), *ModeId.ToString()), Resp, FString());
  return true;
}
bool UEngineWireSubsystem::HandleControlEditorSetFixedDeltaTime(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  double DeltaTime = 0.01667; // Default ~60fps
  if (Payload->HasField(TEXT("deltaTime"))) {
    TSharedPtr<FJsonValue> Value = Payload->TryGetField(TEXT("deltaTime"));
    if (Value.IsValid() && Value->Type == EJson::Number) {
      DeltaTime = Value->AsNumber();
    }
  }

  if (!McpHandlerUtils::IsPlaySessionRunning()) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("NO_ACTIVE_SESSION"),
                              TEXT("set_fixed_delta_time steps a running game; start Play In Editor first (control_editor play)."), nullptr);
    return true;
  }
  if (DeltaTime < 0.0 || DeltaTime > 1.0) {
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"),
                              TEXT("deltaTime must be between 0 (fixed stepping off) and 1 second"), nullptr);
    return true;
  }

  // There is no r.FixedDeltaTime console variable, so the console command this
  // used to run changed nothing. The engine tick reads the fixed step from FApp
  // (UEngine::UpdateTimeAndHandleMaxTickRate). It is switched off again when
  // PIE ends, so the editor never keeps running on a fixed clock.
  const bool bFixed = DeltaTime > 0.0;
  if (bFixed) {
    FApp::SetFixedDeltaTime(DeltaTime);
  }
  FApp::SetUseFixedTimeStep(bFixed);
  static FDelegateHandle ResetOnEndPie;
  if (bFixed && !ResetOnEndPie.IsValid()) {
    ResetOnEndPie = FEditorDelegates::EndPIE.AddLambda([](const bool) {
      FApp::SetUseFixedTimeStep(false);
      FEditorDelegates::EndPIE.Remove(ResetOnEndPie);
      ResetOnEndPie.Reset();
    });
  }

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetBoolField(TEXT("success"), true);
  Resp->SetNumberField(TEXT("fixedDeltaTime"), DeltaTime);
  Resp->SetBoolField(TEXT("fixedTimeStep"), FApp::UseFixedTimeStep());
  SendAutomationResponse(Socket, RequestId, true,
                         bFixed ? FString::Printf(TEXT("Every frame now advances the game by %g s, whatever the frame took, until PIE stops."), DeltaTime)
                                : FString(TEXT("Fixed stepping off; the game follows real time again.")),
                         Resp, FString());
  return true;
}
