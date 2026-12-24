// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"

#include "ISourceControlModule.h"
#include "ISourceControlProvider.h"
#include "SourceControlHelpers.h"
#include "SourceControlOperations.h"

namespace
{
// The packages a checkout or submit names (assetPath, or the paths list), with the asset paths they came
// from; false after the reply when no path was sent, source control is off, or no path names an asset of the project.
// A path that names none is listed in OutSkipped.
bool SourceControlPackagesOrReply(UEngineWireSubsystem *Self, const FString &RequestId,
                                  TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
                                  const TSharedPtr<FJsonObject> &Payload, TArray<FString> &PackageNames,
                                  TArray<FString> &ValidPaths, TArray<TSharedPtr<FJsonValue>> &Skipped) {
  const TArray<FString> AssetPaths = McpGetStringListField(Payload, TEXT("paths"), TEXT("assetPath"));

  if (AssetPaths.Num() == 0) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                        TEXT("assetPath (string) or paths (array) required"),
                        TEXT("INVALID_ARGUMENT"));
    return false;
  }

  if (!ISourceControlModule::Get().IsEnabled()) {
    Self->SendAutomationError(RequestingSocket, RequestId,
                           TEXT("Source control is off: turn it on with sourceControlOp enable and a provider (Git, Perforce or Subversion)."),
                           TEXT("SOURCE_CONTROL_DISABLED"));
    return false;
  }

  // A path that named no asset was dropped without a word, so a typo looked checked out.
  for (const FString &Path : AssetPaths) {
    const FString SafePath = SanitizeProjectRelativePath(Path);
    if (!SafePath.IsEmpty() && McpAssetExists(SafePath)) {
      ValidPaths.Add(SafePath);
      PackageNames.Add(FPackageName::ObjectPathToPackageName(SafePath));
    } else {
      Skipped.Add(MakeShared<FJsonValueString>(Path));
    }
  }

  if (PackageNames.Num() == 0) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetBoolField(TEXT("success"), false);
    Result->SetArrayField(TEXT("skipped"), Skipped);
    Self->SendAutomationResponse(RequestingSocket, RequestId, false,
                           FString::Printf(TEXT("No asset in the project at %s; nothing was sent to source control."),
                                           *FString::Join(AssetPaths, TEXT(", "))), Result,
                           TEXT("NO_VALID_ASSETS"));
    return false;
  }
  return true;
}

// Select a provider, saving the choice to SourceControlSettings.ini (Init without a connection). SetProvider ends in a
// Fatal log for a name no registered provider has (a typo, or a provider whose plugin is off), so only a registered
// name is set. "None" is the module's own default provider, registered like the others.
bool SelectRegisteredSourceControlProvider(ISourceControlModule &SourceControlModule, const FName Name) {
  TArray<FName> Registered;
  SourceControlModule.GetProviderNames(Registered);
  if (!Registered.Contains(Name)) {
    return false;
  }
  SourceControlModule.SetProvider(Name);
  return true;
}
} // namespace

bool UEngineWireSubsystem::HandleSourceControlCheckout(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  TArray<FString> PackageNames;
  TArray<FString> ValidPaths;
  TArray<TSharedPtr<FJsonValue>> Skipped;
  if (!SourceControlPackagesOrReply(this, RequestId, RequestingSocket, Payload, PackageNames, ValidPaths, Skipped)) {
    return true;
  }

  bool bSuccess = SourceControlHelpers::CheckOutFiles(PackageNames, true);

  // After a failure only what is checked out counts: every asset asked for was listed.
  TArray<FString> Held;
  for (int32 Index = 0; Index < PackageNames.Num(); ++Index) {
    const FSourceControlState State = bSuccess ? FSourceControlState() : SourceControlHelpers::QueryFileState(PackageNames[Index], true);
    if (bSuccess || State.bIsCheckedOut || State.bIsAdded) {
      Held.Add(ValidPaths[Index]);
    }
  }
  TArray<TSharedPtr<FJsonValue>> CheckedOutPaths = McpHandlerUtils::ToJsonStringArray(Held);

  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetBoolField(TEXT("success"), bSuccess);
  Result->SetNumberField(TEXT("checkedOut"), Held.Num());
  Result->SetArrayField(TEXT("assets"), CheckedOutPaths);
  Result->SetArrayField(TEXT("skipped"), Skipped);

  SendAutomationResponse(RequestingSocket, RequestId, bSuccess,
                         bSuccess ? TEXT("Assets checked out successfully")
                                  : *FString::Printf(TEXT("Checkout failed: %d of %d assets are checked out"), Held.Num(), PackageNames.Num()),
                         Result,
                         bSuccess ? FString() : TEXT("CHECKOUT_FAILED"));
  return true;
}

bool UEngineWireSubsystem::HandleSourceControlSubmit(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  TArray<FString> PackageNames;
  TArray<FString> ValidPaths;
  TArray<TSharedPtr<FJsonValue>> Skipped;
  if (!SourceControlPackagesOrReply(this, RequestId, RequestingSocket, Payload, PackageNames, ValidPaths, Skipped)) {
    return true;
  }

  FString Description;
  if (!Payload->TryGetStringField(TEXT("description"), Description) ||
      Description.IsEmpty()) {
    Description = TEXT("Automated submission via EngineWire");
  }

  ISourceControlProvider &SourceControlProvider =
      ISourceControlModule::Get().GetProvider();

  // The engine's resolution, which finds the package on disk first: joining the asset extension succeeded for every
  // mounted package, so a level was submitted as Level.uasset, a file that does not exist.
  const TArray<FString> FilePaths = SourceControlHelpers::PackageFilenames(PackageNames);

  TSharedRef<FCheckIn, ESPMode::ThreadSafe> CheckInOperation =
      ISourceControlOperation::Create<FCheckIn>();
  CheckInOperation->SetDescription(FText::FromString(Description));

  ECommandResult::Type Result =
      SourceControlProvider.Execute(CheckInOperation, FilePaths);
  bool bSuccess = (Result == ECommandResult::Succeeded);

  TSharedPtr<FJsonObject> ResultObj = McpHandlerUtils::CreateResultObject();
  ResultObj->SetBoolField(TEXT("success"), bSuccess);
  ResultObj->SetNumberField(TEXT("submitted"),
                            bSuccess ? PackageNames.Num() : 0);
  ResultObj->SetArrayField(TEXT("skipped"), Skipped);

  SendAutomationResponse(
      RequestingSocket, RequestId, bSuccess,
      bSuccess ? TEXT("Assets submitted successfully") : TEXT("Submit failed"),
      ResultObj, bSuccess ? FString() : TEXT("SUBMIT_FAILED"));
  return true;
}

bool UEngineWireSubsystem::HandleSourceControlEnable(
    const FString &RequestId,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  FString Provider;
  if (Payload.IsValid()) {
    Payload->TryGetStringField(TEXT("provider"), Provider);
  }

  ISourceControlModule& SourceControlModule = ISourceControlModule::Get();
  const FName NoProvider(TEXT("None"));

  // No provider named: report the one in use without changing it, "None" when revision control is off, so a caller
  // can note it before switching and put it back after.
  if (Provider.IsEmpty()) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    const bool bOn = SourceControlModule.IsEnabled() && SourceControlModule.GetProvider().IsAvailable();
    Result->SetStringField(TEXT("provider"), SourceControlModule.GetProvider().GetName().ToString());
    Result->SetBoolField(TEXT("connected"), bOn);
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           bOn ? TEXT("Source control is on") : TEXT("Source control is off"), Result, FString());
    return true;
  }

  // Provider "None" turns revision control off, saved to the settings as the editor's own dialog does.
  if (Provider.Equals(TEXT("None"), ESearchCase::IgnoreCase)) {
    const FName Before = SourceControlModule.GetProvider().GetName();
    if (Before != NoProvider) {
      SelectRegisteredSourceControlProvider(SourceControlModule, NoProvider);
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("provider"), SourceControlModule.GetProvider().GetName().ToString());
    Result->SetStringField(TEXT("previousProvider"), Before.ToString());
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           Before != NoProvider ? TEXT("Source control turned off") : TEXT("Source control already off"),
                           Result, FString());
    return true;
  }

  // Asking for another provider while one was enabled answered "already enabled" and switched nothing.
  if (SourceControlModule.IsEnabled() && SourceControlModule.GetProvider().IsAvailable() &&
      SourceControlModule.GetProvider().GetName().ToString().Equals(Provider, ESearchCase::IgnoreCase)) {
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("provider"), SourceControlModule.GetProvider().GetName().ToString());
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Source control already enabled"), Result, FString());
    return true;
  }

  // The provider in use before this call: a provider that cannot connect is not left selected, since the selection is
  // saved to SourceControlSettings.ini and every later editor started with a revision control it could not reach.
  // A name no registered provider has gets the refusal below.
  const FName PreviousProvider = SourceControlModule.GetProvider().GetName();
  const bool bKnownProvider = SelectRegisteredSourceControlProvider(SourceControlModule, FName(*Provider));
  if (bKnownProvider) {
    // SetProvider only selects it (Init without a connection): connect now, so "enabled" means the provider can
    // answer. Subversion outside a working copy, or Git without a repository, is selected yet cannot read a file.
    SourceControlModule.GetProvider().Init(true);
  }

  const bool bEnabled = bKnownProvider && SourceControlModule.IsEnabled() && SourceControlModule.GetProvider().IsAvailable();
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  Result->SetBoolField(TEXT("success"), bEnabled);
  Result->SetStringField(TEXT("provider"), SourceControlModule.GetProvider().GetName().ToString());

  if (bEnabled) {
    SendAutomationResponse(RequestingSocket, RequestId, true,
                           TEXT("Source control enabled"), Result, FString());
  } else {
    // Put back the provider that was in use, saved to the settings again.
    if (bKnownProvider && SourceControlModule.GetProvider().GetName() != PreviousProvider) {
      SelectRegisteredSourceControlProvider(SourceControlModule, PreviousProvider);
    }
    Result->SetStringField(TEXT("provider"), SourceControlModule.GetProvider().GetName().ToString());
    Result->SetBoolField(TEXT("providerRestored"), SourceControlModule.GetProvider().GetName() == PreviousProvider);
    // It pointed at the Editor preferences dialog, the one place an automation caller cannot reach.
    Result->SetStringField(TEXT("error"), bKnownProvider
        ? FString::Printf(TEXT("Provider '%s' could not connect, so the provider in use before is kept: Subversion needs the project inside a working copy, "
               "Perforce a reachable server and workspace, Git a repository at the project root (source_control_init makes one)."), *Provider)
        : FString::Printf(TEXT("Provider '%s' is not available: its plugin must be enabled."), *Provider));
    SendAutomationResponse(RequestingSocket, RequestId, false,
                           Result->GetStringField(TEXT("error")), Result,
                           TEXT("SOURCE_CONTROL_ENABLE_FAILED"));
  }
  return true;
}
