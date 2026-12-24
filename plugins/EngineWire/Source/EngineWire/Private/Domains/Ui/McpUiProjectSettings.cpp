#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Security/McpCodeRunningCalls.h"

#include "Domains/Ui/McpUiPrivate.h"
#include "Domains/Ui/McpUiConfigLayers.h"
#include "Foundation/BridgeHelpers/Properties/McpPropKeptValue.h"
#include "Foundation/BridgeHelpers/Reflection/McpClassResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsProjectConfig.h"
#include "EngineWireSettings.h"
#include "Foundation/BridgeHelpers/Security/McpExternalCommandSettings.h"

#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/EngineVersion.h"

namespace McpUiHandlers {

namespace {

// Friendly category names accepted by get_project_settings {category}.
const TCHAR *SectionForCategory(const FString &Category) {
  static const TMap<FString, const TCHAR *> Map = {
      {TEXT("general"), TEXT("/Script/EngineSettings.GeneralProjectSettings")},
      {TEXT("project"), TEXT("/Script/EngineSettings.GeneralProjectSettings")},
      {TEXT("maps"), TEXT("/Script/EngineSettings.GameMapsSettings")},
      {TEXT("packaging"), TEXT("/Script/DeveloperToolSettings.ProjectPackagingSettings")},
      {TEXT("game"), TEXT("/Script/EngineSettings.GameMapsSettings")},
      {TEXT("mapsandmodes"), TEXT("/Script/EngineSettings.GameMapsSettings")},
      {TEXT("rendering"), TEXT("/Script/Engine.RendererSettings")},
      {TEXT("input"), TEXT("/Script/Engine.InputSettings")},
      {TEXT("physics"), TEXT("/Script/Engine.PhysicsSettings")},
      {TEXT("collision"), TEXT("/Script/Engine.CollisionProfile")},
      {TEXT("audio"), TEXT("/Script/Engine.AudioSettings")},
      {TEXT("engine"), TEXT("/Script/Engine.Engine")},
      {TEXT("gameusersettings"), TEXT("/Script/Engine.GameUserSettings")},
      {TEXT("navigation"), TEXT("/Script/NavigationSystem.NavigationSystemV1")},
      {TEXT("streaming"), TEXT("/Script/Engine.StreamingSettings")},
      {TEXT("garbagecollection"), TEXT("/Script/Engine.GarbageCollectionSettings")},
  };
  const TCHAR *const *Found = Map.Find(McpPlainKey(Category));
  return Found ? *Found : nullptr;
}

// "/Script/Module.Class", a bare "Module.Class", or the class name alone ("GameMapsSettings") -> UClass. A /Script
// class is loaded or does not exist, so FindObject is enough; a LoadObject miss logged a warning into the reply.
UClass *ResolveSettingsClass(const FString &Section) {
  FString Path = Section.TrimStartAndEnd();
  if (Path.IsEmpty()) {
    return nullptr;
  }
  if (!Path.StartsWith(TEXT("/"))) {
    if (!Path.Contains(TEXT("."))) {
      return McpFindTypeQuiet(Path);
    }
    Path = TEXT("/Script/") + Path;
  }
  UClass *Class = FindObject<UClass>(nullptr, *Path);
  // Classes move between modules (UnrealEd.ProjectPackagingSettings is DeveloperToolSettings in UE5):
  // the class name alone still finds it.
  if (!Class) {
    Class = McpFindTypeQuiet(FPackageName::ObjectPathToObjectName(Path));
  }
  return Class;
}

// Every config-flagged property of the class default object, as text.
TSharedPtr<FJsonObject> ExportConfigProperties(UClass *Class, int32 &OutCount) {
  TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
  OutCount = 0;
  UObject *CDO = Class ? Class->GetDefaultObject() : nullptr;
  if (!CDO) {
    return Values;
  }
  for (TFieldIterator<FProperty> It(Class); It; ++It) {
    FProperty *Property = *It;
    if (!Property || !Property->HasAnyPropertyFlags(CPF_Config | CPF_GlobalConfig)) {
      continue;
    }
    FString Text;
    Property->ExportText_InContainer(0, Text, CDO, CDO, CDO, PPF_None);
    // A secret, password, token or key setting is withheld from every reply.
    Values->SetStringField(Property->GetName(), McpConfigLayers::HoldsSecret(Property) ? FString(TEXT("<redacted>")) : Text);
    ++OutCount;
  }
  return Values;
}

// The refusal every branch sends: message and code on the reply, and in its error field.
bool Refuse(const TSharedPtr<FJsonObject> &Resp, FString &Message, FString &ErrorCode, const FString &Text, const TCHAR *Code) {
  Message = Text;
  ErrorCode = Code;
  Resp->SetStringField(TEXT("error"), Message);
  return true;
}

} // namespace

bool HandleProjectSettingsAction(const FString &LowerSub,
                                 const TSharedPtr<FJsonObject> &Payload,
                                 const TSharedPtr<FJsonObject> &Resp,
                                 bool &bSuccess, FString &Message,
                                 FString &ErrorCode) {
  if (LowerSub == TEXT("get_project_settings")) {
    FString Section;
    Payload->TryGetStringField(TEXT("section"), Section);
    FString Category;
    Payload->TryGetStringField(TEXT("category"), Category);
    if (Section.IsEmpty() && !Category.IsEmpty()) {
      const TCHAR *Mapped = SectionForCategory(Category);
      if (!Mapped) {
        return Refuse(Resp, Message, ErrorCode, FString::Printf(
            TEXT("Unknown settings category '%s'. Use a section path such as /Script/Engine.RendererSettings, or one of: general, maps, packaging, rendering, input, physics, collision, audio, engine, navigation"),
            *Category), TEXT("NOT_FOUND"));
      }
      Section = Mapped;
    }

    if (!Section.IsEmpty()) {
      UClass *Class = ResolveSettingsClass(Section);
      // Its CapabilityToken and ScopedCapabilityTokens are secrets.
      if (UEngineWireSettings::IsAutomationTarget(Section, Class)) {
        return Refuse(Resp, Message, ErrorCode, TEXT("get_project_settings cannot read the EngineWire settings section"), TEXT("SETTING_NOT_PERMITTED"));
      }
      if (!Class) {
        return Refuse(Resp, Message, ErrorCode, FString::Printf(TEXT("Settings class not found for section '%s'"), *Section), TEXT("NOT_FOUND"));
      }
      int32 Count = 0;
      TSharedPtr<FJsonObject> Values = ExportConfigProperties(Class, Count);
      FString Key;
      Payload->TryGetStringField(TEXT("key"), Key);
      if (!Key.IsEmpty()) {
        FString Value;
        if (!Values->TryGetStringField(Key, Value)) {
          // UProperty lookup missed: the value may still exist as a raw INI
          // entry (console variables like r.AllowStaticLighting, or keys only
          // meaningful to INI readers). Fall back to the class config file so
          // a set→get round-trip through set_project_setting reads back instead
          // of reporting NOT_FOUND for a value that is genuinely on disk.
          // NOTE: the filename must be the FULL project config path — a bare
          // "DefaultEngine.ini" can resolve to the engine install's file
          // instead of the project's.
          const FString ConfigFile = FPaths::ProjectConfigDir() / FString::Printf(
              TEXT("Default%s.ini"), *Class->ClassConfigName.ToString());
          if (GConfig->GetString(*Section, *Key, Value, *ConfigFile)) {
            Resp->SetStringField(TEXT("key"), Key);
            Resp->SetStringField(TEXT("value"), McpConfigLayers::IsSecretKey(Key) ? FString(TEXT("<redacted>")) : Value);
            Resp->SetStringField(TEXT("source"), TEXT("ini"));
            Resp->SetStringField(
                TEXT("note"),
                TEXT("Raw INI entry, not a live UProperty: present on disk but not applied to the running editor."));
          } else {
            return Refuse(Resp, Message, ErrorCode, FString::Printf(TEXT("Setting '%s' not found in %s"), *Key, *Class->GetPathName()), TEXT("NOT_FOUND"));
          }
        } else {
          Resp->SetStringField(TEXT("key"), Key);
          Resp->SetStringField(TEXT("value"), Value);
        }
        // layers: which config file set it (McpUiConfigLayers.h).
        bool bLayers = false;
        if (Payload->TryGetBoolField(TEXT("layers"), bLayers) && bLayers) {
          McpConfigLayers::AddTo(Class->GetPathName(), Key, Class->ClassConfigName.ToString(), Class->GetConfigName(), *Resp);
        }
      }
      Resp->SetStringField(TEXT("section"), Class->GetPathName());
      Resp->SetStringField(TEXT("configName"), Class->ClassConfigName.ToString());
      // A keyed read answers that key only; the whole section (71 packaging properties) buried it.
      if (Key.IsEmpty()) {
        Resp->SetObjectField(TEXT("settings"), Values);
      }
      Resp->SetNumberField(TEXT("settingCount"), Count);
      bSuccess = true;
      Message = FString::Printf(TEXT("Project settings retrieved (%d config properties)"), Count);
      return true;
    }

    // No section: a compact project overview.
    TSharedPtr<FJsonObject> SettingsObj = MakeShared<FJsonObject>();
    SettingsObj->SetStringField(
        TEXT("engineVersion"),
        FEngineVersion::Current().ToString(EVersionComponent::Minor));
    SettingsObj->SetStringField(TEXT("projectName"), FApp::GetProjectName());
    SettingsObj->SetStringField(TEXT("projectDir"), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
    if (UClass *MapsClass = ResolveSettingsClass(TEXT("/Script/EngineSettings.GameMapsSettings"))) {
      int32 Count = 0;
      SettingsObj->SetObjectField(TEXT("maps"), ExportConfigProperties(MapsClass, Count));
    }
    if (UClass *GeneralClass = ResolveSettingsClass(TEXT("/Script/EngineSettings.GeneralProjectSettings"))) {
      int32 Count = 0;
      SettingsObj->SetObjectField(TEXT("general"), ExportConfigProperties(GeneralClass, Count));
    }
    Resp->SetObjectField(TEXT("settings"), SettingsObj);
    Resp->SetStringField(TEXT("hint"), TEXT("Pass section (e.g. /Script/Engine.RendererSettings) or category (rendering, input, physics, ...) for a full section dump."));
    bSuccess = true;
    Message = TEXT("Project settings retrieved");
    return true;
  }

  if (LowerSub != TEXT("set_project_setting")) {
    return false;
  }

  FString Section;
  FString Key;
  FString Value;
  Payload->TryGetStringField(TEXT("section"), Section);
  Payload->TryGetStringField(TEXT("key"), Key);
  Payload->TryGetStringField(TEXT("value"), Value);

  if (Section.IsEmpty() || Key.IsEmpty()) {
    return Refuse(Resp, Message, ErrorCode, TEXT("section and key are required for set_project_setting"), TEXT("INVALID_ARGUMENT"));
  }

  // A settings class goes to the ini under its own path; [Name] is a raw ini section. Any other name was written
  // under an invented "/Script/<name>" section that nothing reads, and answered success.
  const bool bRawSection = Section.StartsWith(TEXT("[")) && Section.EndsWith(TEXT("]"));
  UClass *Class = bRawSection ? nullptr : ResolveSettingsClass(Section);
  if (!bRawSection && !Class) {
    return Refuse(Resp, Message, ErrorCode, FString::Printf(TEXT("No settings class '%s'. Give a class path (/Script/EngineSettings.GameMapsSettings), its name (GameMapsSettings) or a raw ini section in brackets ([SystemSettings])."), *Section), TEXT("NOT_FOUND"));
  }
  const FString NormalizedSection = Class ? Class->GetPathName() : Section.Mid(1, Section.Len() - 2);

  // The plugin's own settings live under this section; letting the automation
  // channel rewrite them could disable its own token authentication, so that
  // section is refused outright.
  if (UEngineWireSettings::IsAutomationTarget(NormalizedSection, Class)) {
    return Refuse(Resp, Message, ErrorCode, TEXT("set_project_setting cannot target the EngineWire settings section"), TEXT("SETTING_NOT_PERMITTED"));
  }
  FString Why, WhyCode;
  if (McpCodeRunningCalls::RefuseSetting(NormalizedSection, Key, Why, WhyCode)) {
    return Refuse(Resp, Message, ErrorCode, Why, *WhyCode);
  }
  if (!McpExternalCommandSettings::PermitsWrite(NormalizedSection, Key, Value, Why)) {
    return Refuse(Resp, Message, ErrorCode, Why, TEXT("SETTING_NOT_PERMITTED"));
  }

  // Apply to the live settings object when the section is a config class, so
  // the editor sees the change immediately, then persist it to the project's
  // Default<Config>.ini (the old code only wrote DefaultEngine.ini in memory).
  const FString ConfigName = Class ? Class->ClassConfigName.ToString() : FString(TEXT("Engine"));
  FString ConfigFile = FPaths::ConvertRelativePathToFull(
      FPaths::ProjectConfigDir() / FString::Printf(TEXT("Default%s.ini"), *ConfigName));
  bool bAppliedToObject = false;
  bool bPersisted = false;
  if (Class) {
    if (UObject *CDO = Class->GetDefaultObject()) {
      FProperty *Property = Class->FindPropertyByName(FName(*Key));
      if (!Property) {
        // Renderer and engine settings publish their INI key through
        // ConsoleVariable metadata rather than the property name: the key
        // "r.GPUSkin.Support16BitBoneIndex" belongs to bSupport16BitBoneIndex.
        // Matching on the name alone missed that whole family -- most of the
        // r.* surface -- so those keys fell through to the GConfig path, which
        // cannot write a Default*.ini at all.
        for (TFieldIterator<FProperty> It(Class); It; ++It) {
          if (It->GetMetaData(TEXT("ConsoleVariable")) == Key) {
            Property = *It;
            break;
          }
        }
      }
      if (Property) {
        const FMcpKeptValue Before(*Property, CDO);
        if (MCP_PROPERTY_IMPORT_TEXT(Property, *Value, Property->ContainerPtrToValuePtr<void>(CDO), CDO, PPF_None)) {
          bAppliedToObject = true;
          // A per-user class (EditorPerProjectUserSettings) is saved to the user's config, as the settings
          // editor saves it; only a defaultconfig class belongs in the project's Default<Config>.ini.
          if (!Class->HasAnyClassFlags(CLASS_DefaultConfig)) { CDO->SaveConfig(); ConfigFile = FPaths::ConvertRelativePathToFull(Class->GetConfigName()); }
          bPersisted = !Class->HasAnyClassFlags(CLASS_DefaultConfig) || CDO->TryUpdateDefaultConfigFile(FString(), false);
        } else {
          Before.PutBack(); // a struct's text stops at the field it cannot read, the ones before it written
          return Refuse(Resp, Message, ErrorCode, FString::Printf(TEXT("Value '%s' could not be parsed for %s.%s (%s)"), *Value, *Class->GetName(), *Key, *Property->GetCPPType()), TEXT("INVALID_VALUE"));
        }
      }
    }
  }
  if (!bPersisted) {
    // The shared writer makes the path absolute (a relative one never reaches
    // disk) and reads the file back, so a flush that wrote nothing fails here.
    FString PersistError;
    bPersisted = McpHandlerUtils::WriteProjectConfigValue(NormalizedSection, Key, Value, ConfigName, ConfigFile, PersistError);
    if (!bPersisted) {
      return Refuse(Resp, Message, ErrorCode, PersistError, TEXT("PERSIST_FAILED"));
    }
  }

  // A key no settings object holds (a raw ini section such as [EOSSDK.Platform.Name]) is read by engine code from the
  // live config: written only to the file, the running editor read the old value until a restart.
  const bool bAppliedToConfig = !bAppliedToObject && McpHandlerUtils::SetLiveConfigValue(NormalizedSection, Key, Value, ConfigName);

  // Console-variable-backed keys (r.* and the many engine settings that mirror a
  // CVar) used to stop at the INI with a "restart" caveat. When a registered,
  // writable CVar matches the key, apply it live too so the running editor
  // reflects the setting immediately. Read-only CVars are left alone: the engine
  // warns on a write to them and they are restart-only by design.
  bool bAppliedToCvar = false;
  if (IConsoleVariable *CVar = IConsoleManager::Get().FindConsoleVariable(*Key)) {
    if (!CVar->TestFlags(ECVF_ReadOnly)) {
      CVar->Set(*Value, ECVF_SetByProjectSetting);
      bAppliedToCvar = true;
    }
  }

  Resp->SetStringField(TEXT("section"), NormalizedSection);
  Resp->SetStringField(TEXT("key"), Key);
  Resp->SetStringField(TEXT("value"), Value);
  Resp->SetStringField(TEXT("configFile"), ConfigFile);
  Resp->SetBoolField(TEXT("appliedToLiveSettings"), bAppliedToObject);
  Resp->SetBoolField(TEXT("appliedToConsoleVariable"), bAppliedToCvar);
  Resp->SetBoolField(TEXT("appliedToLiveConfig"), bAppliedToConfig);
  Resp->SetBoolField(TEXT("persisted"), bPersisted);
  bSuccess = true;
  if (bAppliedToObject) {
    Message = FString::Printf(TEXT("Set %s.%s = %s"), *NormalizedSection, *Key, *Value);
  } else if (bAppliedToCvar) {
    Message = FString::Printf(
        TEXT("Set %s.%s = %s — applied live to the matching console variable and persisted to %s."),
        *NormalizedSection, *Key, *Value, *ConfigFile);
  } else if (bAppliedToConfig) {
    Message = FString::Printf(TEXT("Set %s.%s = %s in the running editor's config and %s."), *NormalizedSection, *Key, *Value, *ConfigFile);
  } else {
    // Config-file-only write: no UProperty matched (e.g. a console variable
    // such as r.AllowStaticLighting, or a key on an unknown section), so the
    // running editor is unchanged, and the warnings the receipt carries say so.
    Message = FString::Printf(TEXT("Wrote %s.%s = %s to %s (config file only)."), *NormalizedSection, *Key, *Value, *ConfigFile);
    Resp->SetArrayField(TEXT("warnings"), McpHandlerUtils::ToJsonStringArray({FString(TEXT(
        "No live UProperty or registered console variable matched, so the running editor is unchanged; INI readers "
        "pick it up on restart. For an immediate effect, target a UProperty- or CVar-backed key."))}));
  }
  return true;
}

} // namespace McpUiHandlers
