#include "Domains/Landscape/McpLandscapeCreation.h"

#include "Core/Compatibility/McpVersionCompatibility.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "EngineWireSubsystem.h"

bool UEngineWireSubsystem::HandleCreateLandscape(
    const FString &RequestId, const FString &Action,
    const TSharedPtr<FJsonObject> &Payload,
    TSharedPtr<FMcpBridgeWebSocket> RequestingSocket) {
  McpLandscapeCreation::FLandscapeCreationRequest Request;
  Request.Location = ExtractVectorField(Payload, TEXT("location"), FVector::ZeroVector);
  // quadsPerSection is quads per SECTION; a component holds sectionsPerComponent x
  // sectionsPerComponent of them. Storing it as quads per component built 2-section
  // components that disagreed with the imported layout, and 0 sections divided by zero.
  int32 QuadsPerSection = 63;
  if (!Payload->TryGetNumberField(TEXT("quadsPerSection"), QuadsPerSection)) {
    Payload->TryGetNumberField(TEXT("sectionSize"), QuadsPerSection);
  }
  Payload->TryGetNumberField(TEXT("sectionsPerComponent"), Request.SectionsPerComponent);
  if (QuadsPerSection < 7 || QuadsPerSection > 255 || !FMath::IsPowerOfTwo(QuadsPerSection + 1) ||
      (Request.SectionsPerComponent != 1 && Request.SectionsPerComponent != 2)) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("quadsPerSection must be 7, 15, 31, 63, 127 or 255 and sectionsPerComponent 1 or 2"),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  Request.QuadsPerComponent = QuadsPerSection * Request.SectionsPerComponent;

  // componentCount {x, y} wins; otherwise sizeX/sizeY are sizes in quads, so the count is quads / quadsPerComponent.
  const TSharedPtr<FJsonObject> *ComponentCount = nullptr;
  const bool bHasCount = Payload->TryGetObjectField(TEXT("componentCount"), ComponentCount) && ComponentCount;
  const auto Components = [&](const TCHAR *Axis, const TCHAR *SizeField, int32 &Out) {
    double Value = 0.0;
    if (bHasCount && (*ComponentCount)->TryGetNumberField(Axis, Value)) {
      Out = FMath::Max(1, static_cast<int32>(FMath::Min(Value, 1.0e9)));
    } else if (Payload->TryGetNumberField(SizeField, Value) && Value > 0) {
      // A size in vertices like the editor's Overall Resolution (1009 is 16 components of 63 quads) or in quads: the
      // vertex past the last quad needs no extra component, where 1009 used to build 17.
      Out = FMath::Max(1, FMath::DivideAndRoundUp(static_cast<int32>(FMath::Min(Value, 1.0e9)) - 1, Request.QuadsPerComponent));
    }
  };
  Components(TEXT("x"), TEXT("sizeX"), Request.ComponentsX);
  Components(TEXT("y"), TEXT("sizeY"), Request.ComponentsY);
  // The editor's New Landscape holds each axis to whole components under 8192 vertices and to 256 components
  // (ULandscapeEditorObject::ClampLandscapeSize). Past that the height array's size overflows and the import is handed
  // millions of components: a size given in centimetres (sizeX 100000) took the editor down.
  const int32 MaxComponents = FMath::Min(256, 8191 / Request.QuadsPerComponent);
  if (Request.ComponentsX > MaxComponents || Request.ComponentsY > MaxComponents) {
    SendAutomationError(RequestingSocket, RequestId,
                        FString::Printf(TEXT("A landscape of %d quads per component takes at most %d components per axis (%d vertices), the "
                                             "editor's limit; this asks for %d x %d. sizeX and sizeY count vertices or quads, not centimetres. "
                                             "Nothing was created."),
                                        Request.QuadsPerComponent, MaxComponents, MaxComponents * Request.QuadsPerComponent + 1,
                                        Request.ComponentsX, Request.ComponentsY),
                        TEXT("INVALID_ARGUMENT"));
    return true;
  }

  Request.MaterialPath = GetJsonStringField(Payload, TEXT("materialPath"));
  if (Request.MaterialPath.IsEmpty()) {
    Request.MaterialPath = TEXT("/Engine/EngineMaterials/WorldGridMaterial");
  }
  FString ResolvedMaterialPath, MaterialError;
  Request.Material = LoadMaterialForMcp(Request.MaterialPath, ResolvedMaterialPath, MaterialError);
  if (!Request.Material) {
    // A path the sanitizer refused is a refusal, not a missing asset.
    const bool bRefused = SanitizeProjectRelativePath(Request.MaterialPath).IsEmpty();
    SendAutomationError(RequestingSocket, RequestId, MaterialError + TEXT(". Nothing was created."),
                        bRefused ? TEXT("SECURITY_VIOLATION") : TEXT("ASSET_NOT_FOUND"));
    return true;
  }

  Request.World = McpHandlerUtils::GetEditorWorld();
  if (!Request.World) {
    SendAutomationError(RequestingSocket, RequestId,
                        TEXT("Editor world not available"),
                        TEXT("EDITOR_NOT_AVAILABLE"));
    return true;
  }

  Request.Name = McpGetFirstStringField(Payload, {TEXT("name"), TEXT("landscapeName")});
  if (Request.Name.IsEmpty()) {
    SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("name or landscapeName parameter is required for create_landscape"),
        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  const bool bBadChar = Request.Name.FindLastCharByPredicate(
      [](TCHAR C) { return FCString::Strchr(TEXT("/\\:*?\"<>|"), C) != nullptr; }) != INDEX_NONE;
  if (bBadChar || Request.Name.Len() > 128) {
    SendAutomationError(
        RequestingSocket, RequestId,
        TEXT("name must be at most 128 characters and contain none of / \\ : * ? \" < > |"),
        TEXT("INVALID_ARGUMENT"));
    return true;
  }
  // A second landscape under one label left every later sculpt or paint by that name on whichever came first.
  if (FindActorByNameInWorldForMcp(Request.World, Request.Name, true)) {
    SendAutomationError(
        RequestingSocket, RequestId,
        FString::Printf(TEXT("An actor named %s is already in the level; pick another name. Nothing was created."), *Request.Name),
        TEXT("NAME_TAKEN"));
    return true;
  }

  McpLandscapeCreation::BuildLandscape(
      *this, RequestId, RequestingSocket, Request);
  return true;
}
