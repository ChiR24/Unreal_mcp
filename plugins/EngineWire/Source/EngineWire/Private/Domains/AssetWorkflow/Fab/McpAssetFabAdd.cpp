// Copyright (c) 2025 EngineWire Contributors

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Domains/AssetWorkflow/Fab/McpFabImportJson.h"
#include "Domains/AssetWorkflow/Fab/McpFabPostImport.h"
#include "Domains/AssetWorkflow/Fab/McpFabRelocate.h"
#include "McpFabProvider.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"


/**
 * Adds one Fab listing to this project.
 *
 * The whole acquisition happens on Fab's side of the boundary: its signed-in
 * page resolves the listing, mints the download URL and hands it to Fab's own
 * importer. Nothing in this process ever sees the URL, the EOS token or a
 * cookie, so no receipt or log can carry them.
 *
 * This answers as soon as Fab accepts the download, not when the import ends.
 * The download and Fab's importer take minutes and hold the game thread, far
 * past the client's request timeout, and while they do every call answers
 * EDITOR_BLOCKED, so no reply could be sent then. The import runs in the
 * background under an operation id; get_fab_import_status reports it, and it
 * is the asset registry there, not Fab's word, that decides whether content
 * arrived.
 *
 * Fab chooses the destination folder -- FPackImportWorkflow imports to the
 * pack's own name under /Game and honours no caller path -- so the status read
 * reports where the content landed instead of pretending to place it.
 */
bool UEngineWireSubsystem::HandleAddFabAssetToProject(
    const FString &RequestId, const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> Socket) {
  IMcpFabProvider *Provider = McpFabProviderOrReply(this, RequestId, Socket, TEXT("listings cannot be added"));
  if (!Provider) {
    return true;
  }

  FString ListingId;
  if (!Payload->TryGetStringField(TEXT("listingId"), ListingId) || ListingId.IsEmpty()) {
    SendAutomationError(Socket, RequestId, TEXT("'listingId' is required."),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  // Fab picks where the pack lands (and shared /Game/Fab folders) and saves it later, off this request, so no
  // destinationPath can keep a path-restricted caller's import inside its prefixes.
  const FMcpCapabilityPrincipal *Caller = McpCapabilityPrincipal::ActiveRequestPrincipal();
  if (Caller && Caller->IsPathRestricted()) {
    SendAutomationResponse(Socket, RequestId, false,
                           TEXT("A path-restricted principal cannot add Fab content: Fab chooses the folders it imports to."),
                           nullptr, TEXT("PATH_NOT_PERMITTED"));
    return true;
  }

  // Where the import should end up and what it should be called, applied once it has settled. The folder
  // goes through the shared path canonicalizer and must be under /Game; the name must be one an asset can take.
  FString Destination;
  if (Payload->TryGetStringField(TEXT("destinationPath"), Destination) && !Destination.TrimStartAndEnd().IsEmpty()) {
    const FString RequestedDestination = Destination.TrimStartAndEnd();
    Destination = SanitizeProjectRelativePath(RequestedDestination);
    if (Destination.IsEmpty()) {
      SendAutomationResponse(Socket, RequestId, false, McpPathRefusalMessage(TEXT("destinationPath"), RequestedDestination),
                             nullptr, TEXT("INVALID_ARGUMENT"));
      return true;
    }
    Destination.RemoveFromEnd(TEXT("/"));
    if (Destination != TEXT("/Game") && !Destination.StartsWith(TEXT("/Game/"))) {
      SendAutomationError(Socket, RequestId,
                          TEXT("'destinationPath' must be a /Game folder, for example /Game/Props/Barriers."),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
  } else {
    Destination.Reset();
  }
  FString AssetName;
  if (Payload->TryGetStringField(TEXT("assetName"), AssetName) && !AssetName.TrimStartAndEnd().IsEmpty()) {
    AssetName = AssetName.TrimStartAndEnd();
    if (!McpFabRelocate::IsValidAssetName(AssetName)) {
      SendAutomationError(Socket, RequestId,
                          TEXT("'assetName' is letters, digits and underscores, not starting with a digit, 64 characters at most: ConcreteBarrier."),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
  } else {
    AssetName.Reset();
  }

  FMcpFabAddOptions Options;
  Options.RequestKey = Destination + TEXT("|") + AssetName;
  // Once the import settles it is relocated if asked, and the packages it left dirty are saved; the status
  // read reports how both went. Saved again 15 and 60 seconds later, for what the engine finishes after
  // the registry went quiet.
  Options.PostImport = [Destination, AssetName](FMcpFabAddResult &Result, TArray<FString> &Paths) {
    McpFabPostImport::Run(Result, Paths, Destination, AssetName);
  };
  Options.SaveAgain = [](FMcpFabAddResult &Result, const TArray<FString> &Paths) {
    McpFabPostImport::SaveAgain(Result, Paths);
  };
  bool bCombineMeshes = false;
  if (Payload->TryGetBoolField(TEXT("combineMeshes"), bCombineMeshes)) {
    Options.CombineMeshes = bCombineMeshes;
  }
  // The tier a Megascans listing is fetched at; anything but the four tiers is refused here, before the
  // adapter is asked, so no other text ever reaches the page.
  FString Quality;
  if (Payload->TryGetStringField(TEXT("quality"), Quality) && !Quality.IsEmpty()) {
    Quality = Quality.ToLower();
    if (Quality != TEXT("raw") && Quality != TEXT("high") && Quality != TEXT("mid") &&
        Quality != TEXT("low")) {
      SendAutomationError(Socket, RequestId,
                          TEXT("'quality' is one of raw, high, mid or low."),
                          TEXT("INVALID_ARGUMENT"));
      return true;
    }
    Options.Quality = Quality;
  }

  TWeakObjectPtr<UEngineWireSubsystem> WeakThis(this);
  const bool bStarted = Provider->AddToProject(
      ListingId, Options, [WeakThis, RequestId, Socket, ListingId](const FMcpFabAddResult &Result) {
        AsyncTask(ENamedThreads::GameThread, [WeakThis, RequestId, Socket, ListingId, Result]() {
          UEngineWireSubsystem *Self = WeakThis.Get();
          if (Self == nullptr) {
            return;
          }
          // Back on the game thread after the dispatch ended: inside the request's brackets again (principal, change watch,
          // undo block, journal), which a reply sent straight from here would skip.
          Self->RunLatentReply(RequestId, TEXT("manage_asset add_fab_asset_to_project"), [Self, RequestId, Socket, ListingId, Result]() {
            TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
            Data->SetStringField(TEXT("listingId"), ListingId);
            Data->SetBoolField(TEXT("accepted"), Result.bAccepted);
            if (!Result.OperationId.IsEmpty()) {
              Data->SetStringField(TEXT("operationId"), Result.OperationId);
            }
            if (!Result.bAccepted) {
              // A full queue names the import at its head and the call that reads it.
              if ((Result.ErrorCode == TEXT("QUEUE_FULL") || Result.ErrorCode == TEXT("ADD_ALREADY_RUNNING")) && !Result.OperationId.IsEmpty()) {
                Data->SetObjectField(TEXT("nextCall"), McpFabImportJson::MakeStatusNextCall(Result.OperationId));
              }
              Self->SendAutomationResponse(Socket, RequestId, false, Result.Error, Data, Result.ErrorCode);
              return;
            }
            McpFabImportJson::SetAddFacts(Data, Result);
            if (!Result.Phase.IsEmpty()) {
              Data->SetStringField(TEXT("phase"), Result.Phase);
            }
            if (Result.QueuePosition > 0) {
              Data->SetNumberField(TEXT("queuePosition"), Result.QueuePosition);
            }
            Data->SetBoolField(TEXT("alreadyRunning"), Result.bAlreadyRunning);
            const bool bQueued = Result.Phase == TEXT("queued");
            Data->SetObjectField(
                TEXT("task"), McpFabImportJson::MakeTask(Result.OperationId, bQueued ? TEXT("queued") : TEXT("running")));
            Data->SetStringField(
                TEXT("note"),
                TEXT("Not imported yet. Poll asset.query_marketplace with lookup=fab_import_status and this operationId until phase is done or failed; do not call this add again. "
                     "One import runs at a time: an add made while another runs is queued and starts by itself, in order, and that read lists the queue. "
                     "While Fab imports, the editor is held and every call, the status read included, answers EDITOR_BLOCKED: keep polling. "
                     "Fab chooses the destination folder unless destinationPath names one; the status read reports importedRoot, and asset.move relocates a folder later. "
                     "The packages the import creates are saved when it settles and again 15 and 60 seconds later; the status read reports saved, savedCount and unsavedPackages, so a package that could not be saved is named there."));
            Self->SendAutomationResponse(
                Socket, RequestId, true,
                bQueued
                    ? FString::Printf(TEXT("Fab is busy with another import, so %s is queued (position %d) as operation %s; it starts by itself when the running import ends."),
                                      *ListingId, Result.QueuePosition, *Result.OperationId)
                    : FString::Printf(TEXT("Fab accepted the download of %s; operation %s continues in the background."),
                                      *ListingId, *Result.OperationId),
                Data, FString());
          });
        });
      });

  if (!bStarted) {
    SendAutomationError(Socket, RequestId,
                        TEXT("The Fab adapter refused the request."),
                        TEXT("NOT_SUPPORTED"));
  }
  return true;
}
