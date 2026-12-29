#include "Foundation/BridgeHelpers/Security/McpAssetPathCanonical.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Core/Requests/McpVisitAssets.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetDirs.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "EngineWireSubsystem.h"

#include "EditorValidatorSubsystem.h"
#include "Modules/ModuleManager.h"

namespace McpSystemControlHandlers {
namespace {
TArray<TSharedPtr<FJsonValue>> McpTextValues(const TArray<FText>& Texts) {
  TArray<TSharedPtr<FJsonValue>> Out;
  for (const FText& Text : Texts) {
    Out.Add(MakeShared<FJsonValueString>(Text.ToString()));
  }
  return Out;
}

// Runs the project's and the engine's Data Validation on one loaded asset (what the editor's Validate Assets
// menu runs): its verdict, and its errors and warnings when it has any. Loading alone passed an asset whose
// validators reject it.
EDataValidationResult McpRunDataValidation(UEditorValidatorSubsystem* Validator, UObject* Asset,
                                           const TSharedPtr<FJsonObject>& Row) {
  TArray<FText> Errors, Warnings;
  const EDataValidationResult Verdict =
      Validator->IsAssetValid(FAssetData(Asset), Errors, Warnings, EDataValidationUsecase::Script);
  Row->SetStringField(TEXT("dataValidation"), Verdict == EDataValidationResult::Valid ? TEXT("valid")
                                              : Verdict == EDataValidationResult::Invalid ? TEXT("invalid")
                                                                                          : TEXT("notValidated"));
  if (Errors.Num() > 0) {
    Row->SetArrayField(TEXT("errors"), McpTextValues(Errors));
  }
  if (Warnings.Num() > 0) {
    Row->SetArrayField(TEXT("warnings"), McpTextValues(Warnings));
  }
  return Verdict;
}
// One path of the call: its row, and for a folder what the checks of its assets came to.
struct FPathCheck {
  TSharedPtr<FJsonObject> Row;
  bool bFolder = false;
  int32 AssetCount = 0;
  TArray<FString> Failed;
  TArray<TSharedPtr<FJsonValue>> Issues; // the assets the validators said something about, at most 20
  TArray<TSharedPtr<FJsonValue>> Usage;  // missing material usage flags, at most 40, each with its asset
  int32 UsageCount = 0;
  int32 Counts[3] = {0, 0, 0};           // invalid, valid, notValidated (EDataValidationResult order)
};

struct FValidateRun {
  TArray<FPathCheck> Checks;
  TArray<FSoftObjectPath> Assets;
  TArray<int32> CheckOf; // the path of the call each asset belongs to
  TWeakObjectPtr<UEditorValidatorSubsystem> Validator;
  bool bUsage = false;

  FPathCheck& Add(const FString& Path, bool bValid, const TCHAR* Kind, const FString& Message) {
    FPathCheck& Check = Checks.AddDefaulted_GetRef();
    Check.Row = MakeShared<FJsonObject>();
    Check.Row->SetStringField(TEXT("path"), Path);
    Check.Row->SetBoolField(TEXT("isValid"), bValid);
    Check.Row->SetStringField(TEXT("kind"), Kind);
    Check.Row->SetStringField(TEXT("message"), Message);
    return Check;
  }

  void Look(int32 Index, UObject* Asset) {
    FPathCheck& Check = Checks[CheckOf[Index]];
    const TArray<TSharedPtr<FJsonValue>> Missing = bUsage && Asset ? McpMissingMaterialUsage(Asset) : TArray<TSharedPtr<FJsonValue>>();
    if (!Check.bFolder) {
      Check.Row->SetStringField(TEXT("message"), Asset ? TEXT("Asset loaded successfully") : TEXT("Asset exists but failed to load"));
      const bool bRejected = Asset && Validator.IsValid() && McpRunDataValidation(Validator.Get(), Asset, Check.Row) == EDataValidationResult::Invalid;
      if (Missing.Num() > 0) {
        Check.Row->SetArrayField(TEXT("materialUsage"), Missing);
      }
      Check.Row->SetBoolField(TEXT("isValid"), Asset && !bRejected && Missing.Num() == 0);
      return;
    }
    if (!Asset) {
      Check.Failed.Add(Assets[Index].ToString());
      return;
    }
    for (const TSharedPtr<FJsonValue>& One : Missing) {
      One->AsObject()->SetStringField(TEXT("asset"), Assets[Index].ToString());
      Check.UsageCount += 1;
      if (Check.Usage.Num() < 40) {
        Check.Usage.Add(One);
      }
    }
    if (Validator.IsValid()) {
      TSharedPtr<FJsonObject> Issue = MakeShared<FJsonObject>();
      Issue->SetStringField(TEXT("asset"), Assets[Index].ToString());
      const EDataValidationResult Verdict = McpRunDataValidation(Validator.Get(), Asset, Issue);
      Check.Counts[FMath::Clamp(static_cast<int32>(Verdict), 0, 2)] += 1;
      if (Check.Issues.Num() < 20 && (Issue->HasField(TEXT("errors")) || Issue->HasField(TEXT("warnings")) || Verdict == EDataValidationResult::Invalid)) {
        Check.Issues.Add(MakeShared<FJsonValueObject>(Issue));
      }
    }
  }

  // A folder's row, once all its assets were looked at.
  void Close(FPathCheck& Check) const {
    const TArray<FString> Shown(Check.Failed.GetData(), FMath::Min(Check.Failed.Num(), 20));
    Check.Row->SetStringField(TEXT("message"), Check.Failed.Num() == 0
        ? FString::Printf(TEXT("All %d asset(s) loaded successfully"), Check.AssetCount)
        : FString::Printf(TEXT("%d of %d asset(s) failed to load: %s"), Check.Failed.Num(), Check.AssetCount, *FString::Join(Shown, TEXT(", "))));
    Check.Row->SetNumberField(TEXT("assetCount"), Check.AssetCount);
    if (Validator.IsValid()) {
      TSharedPtr<FJsonObject> Verdicts = MakeShared<FJsonObject>();
      Verdicts->SetNumberField(TEXT("valid"), Check.Counts[1]);
      Verdicts->SetNumberField(TEXT("invalid"), Check.Counts[0]);
      Verdicts->SetNumberField(TEXT("notValidated"), Check.Counts[2]);
      Check.Row->SetObjectField(TEXT("dataValidation"), Verdicts);
      if (Check.Issues.Num() > 0) {
        Check.Row->SetArrayField(TEXT("issues"), Check.Issues);
      }
    }
    // The count says the folder was checked; the list only when it holds something.
    if (bUsage) {
      Check.Row->SetNumberField(TEXT("materialUsageCount"), Check.UsageCount);
    }
    if (Check.UsageCount > 0) {
      Check.Row->SetArrayField(TEXT("materialUsage"), Check.Usage);
    }
    Check.Row->SetBoolField(TEXT("isValid"), Check.Failed.Num() == 0 && Check.Counts[0] == 0 && Check.UsageCount == 0);
  }
};
// An invalid asset is a finding, not a transport error: results[] says which path failed.
void AnswerValidation(UEngineWireSubsystem& Bridge, const FString& RequestId, FSystemControlSocket Socket, FValidateRun& Run) {
  TArray<TSharedPtr<FJsonValue>> Results;
  int32 InvalidCount = 0;
  for (FPathCheck& Check : Run.Checks) {
    if (Check.bFolder) {
      Run.Close(Check);
    }
    InvalidCount += Check.Row->GetBoolField(TEXT("isValid")) ? 0 : 1;
    Results.Add(MakeShared<FJsonValueObject>(Check.Row));
  }
  TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
  Result->SetBoolField(TEXT("success"), true);
  Result->SetBoolField(TEXT("isValid"), InvalidCount == 0);
  Result->SetArrayField(TEXT("results"), Results);
  Result->SetNumberField(TEXT("checkedCount"), Results.Num());
  Result->SetNumberField(TEXT("invalidCount"), InvalidCount);
  Bridge.SendAutomationResponse(Socket, RequestId, true,
      InvalidCount == 0 ? TEXT("Asset validation completed; all assets valid")
                        : FString::Printf(TEXT("Asset validation completed; %d of %d path(s) invalid - see results[]"), InvalidCount, Results.Num()),
      Result, FString());
}
} // namespace

bool HandleValidateAssets(UEngineWireSubsystem* Self,
                          const FString& RequestId,
                          const TSharedPtr<FJsonObject>& Payload,
                          FSystemControlSocket RequestingSocket) {
  TArray<FString> PathsToValidate;

  const TArray<TSharedPtr<FJsonValue>>* PathsArray = nullptr;
  if (Payload->TryGetArrayField(TEXT("paths"), PathsArray) && PathsArray) {
    for (const TSharedPtr<FJsonValue>& PathValue : *PathsArray) {
      if (PathValue.IsValid() && PathValue->Type == EJson::String) {
        FString Path = PathValue->AsString();
        Path.TrimStartAndEndInline();
        if (!Path.IsEmpty()) {
          PathsToValidate.Add(Path);
        }
      }
    }
  }

  // assetPath and path are both validated when both are given; path used to be dropped.
  for (const TCHAR* Field : {TEXT("assetPath"), TEXT("path")}) {
    FString SinglePath;
    if (Payload->TryGetStringField(Field, SinglePath)) {
      SinglePath.TrimStartAndEndInline();
      if (!SinglePath.IsEmpty()) {
        PathsToValidate.AddUnique(SinglePath);
      }
    }
  }

  if (PathsToValidate.IsEmpty()) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("validate_assets requires paths, assetPath, or path"),
                              TEXT("INVALID_ARGUMENT"));
    return true;
  }

  const bool bRecursive = Payload->HasField(TEXT("recursive"))
      ? GetJsonBoolField(Payload, TEXT("recursive"))
      : true;
  // The plugin is optional and its module delay-loaded: where a project turned it off, reaching its subsystem would
  // fail the delay-load and take the editor down.
  const bool bDataValidation = GetJsonBoolField(Payload, TEXT("dataValidation"));
  if (bDataValidation && !FModuleManager::Get().IsModuleLoaded(TEXT("DataValidation"))) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                              TEXT("dataValidation needs the Data Validation plugin, which this project has turned "
                                   "off; nothing was validated. Call again without dataValidation to check loading."),
                              TEXT("DATAVALIDATION_PLUGIN_NOT_ENABLED"));
    return true;
  }
  const TSharedRef<FValidateRun> Run = MakeShared<FValidateRun>();
  Run->Validator = bDataValidation && GEditor ? GEditor->GetEditorSubsystem<UEditorValidatorSubsystem>() : nullptr;
  Run->bUsage = GetJsonBoolField(Payload, TEXT("materialUsage"));
  // Folders by the registry itself: UEditorAssetLibrary answers no question while a game runs, and one that is there read as missing.
  const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
  for (const FString& RawPath : PathsToValidate) {
    FString Path = RawPath;
    McpAssetPathCanonical::MapContentRootInline(Path);
    const FString SafePath = SanitizeProjectRelativePath(Path);
    FAssetData Data;
    if (SafePath.IsEmpty()) {
      Run->Add(RawPath, false, TEXT("invalid"), McpPathRefusalMessage(TEXT("asset path"), RawPath));
    } else if (McpAssetExists(SafePath, &Data)) {
      Run->Add(SafePath, false, TEXT("asset"), FString());
      Run->Assets.Emplace(MCP_ASSET_DATA_GET_SOFT_PATH(Data));
    } else if (Registry.PathExists(FName(*SafePath)) || DoesAssetDirectoryExistOnDisk(SafePath)) {
      // A directory used to pass just for existing; every asset in it is loaded like a single path.
      FPathCheck& Folder = Run->Add(SafePath, false, TEXT("directory"), FString());
      Folder.bFolder = true;
      TArray<FAssetData> Held;
      Registry.GetAssetsByPath(FName(*SafePath), Held, bRecursive);
      Held.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });
      for (const FAssetData& Each : Held) {
        Run->Assets.Emplace(MCP_ASSET_DATA_GET_SOFT_PATH(Each));
      }
      Folder.AssetCount = Held.Num();
    } else {
      Run->Add(SafePath, false, TEXT("missing"), TEXT("Asset or directory not found"));
    }
    while (Run->CheckOf.Num() < Run->Assets.Num()) {
      Run->CheckOf.Add(Run->Checks.Num() - 1);
    }
  }
  McpVisitAssets(*Self, RequestId, TEXT("system_control validate_assets"), RequestingSocket, Run->Assets,
                 [Run](int32 Index, UObject* Asset) { Run->Look(Index, Asset); },
                 [Run, RequestId, RequestingSocket](UEngineWireSubsystem& Live) { AnswerValidation(Live, RequestId, RequestingSocket, *Run); });
  return true;
}

}
