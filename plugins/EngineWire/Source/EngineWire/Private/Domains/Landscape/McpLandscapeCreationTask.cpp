#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Domains/Landscape/McpLandscapeCreation.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "Materials/MaterialInterface.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"

namespace McpLandscapeCreation {
void BuildLandscape(
    UEngineWireSubsystem &Subsystem, const FString &RequestId,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket,
    const FLandscapeCreationRequest &Request) {
  // Open before the spawn, as the editor's own New Landscape does: opened after it, undo reverted the import alone and
  // left an actor with no components in the level.
  FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Create Landscape")),
                                          EMcpMutationDurability::EditorStateOnly, TArray<UObject *>());
  FActorSpawnParameters SpawnParams;
  SpawnParams.SpawnCollisionHandlingOverride =
      ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  ALandscape *Landscape = Request.World->SpawnActor<ALandscape>(
      ALandscape::StaticClass(), Request.Location, FRotator::ZeroRotator,
      SpawnParams);
  if (!Landscape) {
    Subsystem.SendAutomationError(RequestingSocket, RequestId,
                                  TEXT("Failed to spawn landscape actor"),
                                  TEXT("SPAWN_FAILED"));
    return;
  }

  // The editor's New Landscape scale. A spawned Landscape keeps the engine's old default of 128 x 128 x 256, so a quad
  // was 128 units wide and heights spanned another range than every landscape made in the editor.
  Landscape->SetActorRelativeScale3D(FVector(100.0f, 100.0f, 100.0f));
  Landscape->ComponentSizeQuads = Request.QuadsPerComponent;
  // HandleCreateLandscape guarantees 1 or 2 sections, so this never divides by zero.
  const int32 QuadsPerSection = Request.QuadsPerComponent / Request.SectionsPerComponent;
  Landscape->SubsectionSizeQuads = QuadsPerSection;
  Landscape->NumSubsections = Request.SectionsPerComponent;

  Landscape->LandscapeMaterial = Request.Material;

#if !MCP_HAS_LANDSCAPE_IMPORT_EDIT_LAYERS
  // Import() owns the landscape GUID and the ULandscapeInfo on 5.5+, exactly
  // as the engine's own New Landscape flow does. Pre-seeding them registered a
  // ULandscapeInfo under a different GUID than the one Import went on to use,
  // and the components it then built carried no data for the default edit
  // layer -- which tripped `check(ComponentLayerData != nullptr)` inside
  // LandscapeEdit.cpp and took the whole editor down.
  if (!Landscape->GetLandscapeGuid().IsValid()) {
    Landscape->SetLandscapeGuid(FGuid::NewGuid());
  }
  Landscape->CreateLandscapeInfo();
#endif

  const int32 VertX = Request.ComponentsX * Request.QuadsPerComponent + 1;
  const int32 VertY = Request.ComponentsY * Request.QuadsPerComponent + 1;
  TArray<uint16> HeightArray;
  HeightArray.Init(32768, VertX * VertY);

  const int32 InMinX = 0;
  const int32 InMinY = 0;
  const int32 InMaxX = Request.ComponentsX * Request.QuadsPerComponent;
  const int32 InMaxY = Request.ComponentsY * Request.QuadsPerComponent;

  TMap<FGuid, TArray<uint16>> ImportHeightData;
  ImportHeightData.Add(FGuid(), HeightArray);
  TMap<FGuid, TArray<FLandscapeImportLayerInfo>> ImportLayerInfos;
  ImportLayerInfos.Add(FGuid(), TArray<FLandscapeImportLayerInfo>());

  {
#if MCP_HAS_LANDSCAPE_IMPORT_EDIT_LAYERS
    // Import() is what ALLOCATES the ULandscapeComponents. SetHeightData()
    // only writes into components that already exist, so on its own it built
    // nothing: the actor landed in the level with zero components, zero
    // bounds and no surface, while create_landscape still reported back the
    // requested component count and extent as though it had been built. Every
    // downstream landscape call then failed the same silent way -- the sculpt
    // brush answered "Landscape sculpted" with modifiedVertices 0 because
    // GetLandscapeExtent had no components to report an extent for.
    // Mirrors the engine's own New Landscape call verbatim: a fresh GUID, the
    // vertex-space region, quads PER SUBSECTION, and an empty edit-layer view
    // so Import creates the default layer itself once the components exist.
    Landscape->Import(FGuid::NewGuid(), InMinX, InMinY, InMaxX, InMaxY,
                      Request.SectionsPerComponent, QuadsPerSection,
                      ImportHeightData, nullptr, ImportLayerInfos,
                      ELandscapeImportAlphamapType::Layered,
                      TArrayView<const FLandscapeLayer>());
#else
    PRAGMA_DISABLE_DEPRECATION_WARNINGS
    // The same vertex-space region and quads per section as 5.5+: component
    // indices and quads per component disagreed with the height data's size.
    Landscape->Import(FGuid::NewGuid(), InMinX, InMinY, InMaxX, InMaxY,
                      Request.SectionsPerComponent, QuadsPerSection,
                      ImportHeightData, nullptr,
                      ImportLayerInfos, ELandscapeImportAlphamapType::Layered,
                      nullptr);
    PRAGMA_ENABLE_DEPRECATION_WARNINGS
    Landscape->CreateDefaultLayer();
#endif
  }

  if (Landscape->GetRootComponent() &&
      !Landscape->GetRootComponent()->IsRegistered()) {
    Landscape->RegisterAllComponents();
  }
  Landscape->PostEditChange();
  // Labelled once Import gave it its GUID: a label change looks its ULandscapeInfo up by GUID, and UE 5.0 asserts on
  // the invalid GUID of a landscape not yet imported.
  Landscape->SetActorLabel(Request.Name);

  // Refuse to report success for an empty shell. Everything below used to be
  // echoed straight back from Request, so a landscape that built nothing was
  // indistinguishable from one that built correctly.
  const int32 BuiltComponents = Landscape->LandscapeComponents.Num();
  if (BuiltComponents == 0) {
    // The empty actor goes again, so the refusal leaves the level as it was.
    if (UWorld *Owner = Landscape->GetWorld()) {
      Owner->EditorDestroyActor(Landscape, true);
    }
    Subsystem.SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("Landscape actor was spawned but no components were built, so it was removed again; nothing was added."),
        TEXT("LANDSCAPE_BUILD_FAILED"));
    return;
  }
  const FBox BuiltBounds = Landscape->GetComponentsBoundingBox(true);

  TSharedPtr<FJsonObject> Resp = McpHandlerUtils::CreateResultObject();
  Resp->SetNumberField(TEXT("builtComponents"), BuiltComponents);
  Resp->SetStringField(TEXT("landscapePath"),
                       Landscape->GetPackage()->GetPathName());
  Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
  Resp->SetNumberField(TEXT("componentsX"), Request.ComponentsX);
  Resp->SetNumberField(TEXT("componentsY"), Request.ComponentsY);
  Resp->SetNumberField(TEXT("quadsPerComponent"), Request.QuadsPerComponent);
  // The editor's Overall Resolution: vertices along each side.
  Resp->SetNumberField(TEXT("resolutionX"), Request.ComponentsX * Request.QuadsPerComponent + 1);
  Resp->SetNumberField(TEXT("resolutionY"), Request.ComponentsY * Request.QuadsPerComponent + 1);
  // Measured from the built components, not computed from the request.
  Resp->SetNumberField(TEXT("extentX"), BuiltBounds.GetExtent().X);
  Resp->SetNumberField(TEXT("extentY"), BuiltBounds.GetExtent().Y);
  Resp->SetStringField(TEXT("material"), GetPathNameSafe(Landscape->LandscapeMaterial.Get()));
  McpHandlerUtils::AddVerification(Resp, Landscape);
  Transaction.DescribeInto(Resp);

  Subsystem.SendAutomationResponse(RequestingSocket, RequestId, true,
                                   TEXT("Landscape created successfully"), Resp,
                                   FString());
}
}
