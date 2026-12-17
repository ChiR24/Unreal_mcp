#pragma once

// MCP Core
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/BridgeHelpers/Assets/McpMaterialRecompile.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/MaterialAuthoring/McpMatEditStep.h"
#include "Domains/MaterialAuthoring/McpMatMainInputs.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

// JSON & Serialization
#include "Dom/JsonObject.h"

// Engine Version
#include "Misc/EngineVersionComparison.h"


// Asset Registry
#include "AssetRegistry/AssetRegistryModule.h"

// Material Core
#include "Materials/Material.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Engine/Texture.h"

#include MCP_MATERIAL_DOMAIN_HEADER

// Material Expressions (Basic)
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionClamp.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionFresnel.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNoise.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionPanner.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionReflectionVectorWS.h"

// Material Expressions (Parameters)
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionVectorParameter.h"

// Material Expressions (Utility)
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExpressionComponentMask.h"

// Factories
#include "Factories/MaterialFactoryNew.h"
#include "Factories/MaterialFunctionFactoryNew.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"

// Core
#include "EditorAssetLibrary.h"

// Landscape (UE 5.0+)
#include "LandscapeLayerInfoObject.h"

namespace McpMaterialAuthoringHandlers
{
// The material root output is a UMaterialGraphNode_Root, not a UMaterialExpression, so it is
// never present in the expression list every node lookup here walks. It is addressed by the
// "Main" sentinel instead. Callers reach for the name the material editor shows them, and the
// resulting miss used to surface as NODE_NOT_FOUND on a graph that cannot be terminated any
// other way, so accept the spellings people actually type.
inline bool IsMaterialRootTarget(const FString& TargetNodeId)
{
  const FString Key = McpPlainKey(TargetNodeId.TrimStartAndEnd());
  if (Key.IsEmpty() || Key == TEXT("main") || Key == TEXT("root") || Key == TEXT("rootnode") ||
      Key == TEXT("output") || Key == TEXT("materialoutput") || Key == TEXT("material")) {
    return true;
  }
  // The graph node class name, plus the instance index the editor appends ("..._Root_0").
  static const FString RootClassKey(TEXT("materialgraphnoderoot"));
  if (Key.StartsWith(RootClassKey)) {
    const FString Suffix = Key.RightChop(RootClassKey.Len());
    return Suffix.IsEmpty() || Suffix.IsNumeric();
  }
  return false;
}

// Root inputs are matched by name against fixed literals. FString comparison already ignores
// case, so only the separators a caller may type ("Base Color") need removing.
inline FString NormalizeMaterialInputName(const FString& InputName)
{
  FString Key = InputName.TrimStartAndEnd();
  Key.ReplaceInline(TEXT(" "), TEXT(""));
  Key.ReplaceInline(TEXT("_"), TEXT(""));
  return Key;
}

// Reads `additionalOutputs` onto a Custom node (false when the payload has none) and rebuilds its output pins.
bool ApplyCustomAdditionalOutputs(UMaterialExpressionCustom* Custom, const TSharedPtr<FJsonObject>& Payload);
// "Float1".."Float4" / "MaterialAttributes", with or without "CMOT_", into Out; false, Out untouched, for anything else.
bool ParseCustomOutputType(FString Type, ECustomMaterialOutputType& Out);
// What add_custom_expression and update_custom_expression would make of an unknown outputType or entry type (a Float1
// pin) or of an inputs or additionalOutputs entry with no name (nothing), checked before the node is made or changed:
// the refusal, or empty when the payload holds.
FString CheckCustomExpressionPayload(const TSharedPtr<FJsonObject>& Payload);
// Rebuilds Inputs from payload `inputs` [{name}]; an input that keeps its name keeps its wire.
void ApplyCustomInputs(UMaterialExpressionCustom* Custom, const TSharedPtr<FJsonObject>& Payload);

// String -> enum parsers shared by create_material and the set_* handlers; false when the name is unknown.
bool ParseMaterialDomain(const FString& Value, EMaterialDomain& Out);
bool ParseBlendMode(const FString& Value, EBlendMode& Out);
bool ParseShadingModel(const FString& Value, EMaterialShadingModel& Out);
bool ParseTranslucencyLightingMode(const FString& Value, ETranslucencyLightingMode& Out);
// "Surface" for MD_Surface: an enumerator's name after its prefix ("Unknown" when unnamed).
FString MaterialEnumShortName(const UEnum* Enum, int64 Value);
FString ValidMaterialDomains();
FString ValidBlendModes();
FString ValidShadingModels();
FString ValidTranslucencyLightingModes();
UMaterialExpression* FindExpressionByIdOrName(UMaterial* Material, const FString& NodeIdOrName);
UMaterialExpression* FindExpressionByIdOrNameInFunction(UMaterialFunction* Function, const FString& NodeIdOrName);
UObject* LoadMaterialOrFunction(const FString& AssetPath, UMaterial*& OutMaterial, UMaterialFunction*& OutFunction);
void AddExpressionToContainer(UMaterial* Material, UMaterialFunction* Function, UMaterialExpression* Expr);
// Expr placed at X, Y in the loaded host, the edit finished (McpFinishMaterialEdit) and the reply begun: the host, nodeId
// and the placement fields. OutPlacementWarning, when given, gets the overlap warning (empty when the place is clear).
TSharedPtr<FJsonObject> PlaceMaterialExpression(const FString& RequestId, UMaterial* Material, UMaterialFunction* Function,
                                                UMaterialExpression* Expr, float X, float Y, FString* OutPlacementWarning = nullptr);
FString FunctionInputTypeToString(EFunctionInputType InType);
void AppendMaterialInfoConnections(UMaterial* Material, UMaterialFunction* Function, const TSharedPtr<FJsonObject>& Payload, const TSharedPtr<FJsonObject>& Result);
bool HandleCreateMaterial(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// Applies whichever of blendMode / materialDomain / shadingModel the payload carries; false with OutError
// ("Invalid <field> ... Valid values: ...") on the first unparseable one.
bool ApplyMaterialEnumFields(UMaterial* Material, const TSharedPtr<FJsonObject>& Payload, FString& OutError);
// The shared create_* prelude: a name that sanitizing changes only in underscores, a validated package path
// (RequestedPath, else DefaultPath) whose parent folder exists or is made, and no asset already there.
// Sends the refusal itself and returns false on any failure.
bool PrepareNewMaterialAsset(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                             const FString& RawName, FString RequestedPath, const TCHAR* DefaultPath, const TCHAR* Noun,
                             FString& OutName, FString& OutPackagePath, bool& bOutParentFolderCreated);
// The shared create_* tail: the asset registry hears of Asset before the save (as 5.7 requires), it is saved unless
// the payload's save is false, and the reply begun carries its verification, saved, and parentFolderCreated when
// the folder had to be made.
TSharedPtr<FJsonObject> FinishNewMaterialAsset(UObject* Asset, const TSharedPtr<FJsonObject>& Payload, bool bParentFolderCreated);
// set_blend_mode / set_material_domain / set_shading_model / set_translucency_lighting_mode.
bool HandleSetMaterialEnumProperty(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddTextureSample(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddTextureCoordinate(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// add_scalar_parameter / add_vector_parameter / add_static_switch_parameter.
bool HandleAddParameterNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// add_math_node, add_world_position/.../add_voronoi, add_if, add_switch.
bool HandleAddClassNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddCustomExpression(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConnectNodes(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDisconnectNodes(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateMaterialFunction(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateParameterCollection(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFunctionInputsOutputs(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleUseMaterialFunction(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCreateMaterialInstance(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetScalarParameterValue(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetVectorParameterValue(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetTextureParameterValue(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddLandscapeLayer(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleConfigureLayerBlend(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileMaterial(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// After PostEditChange: translation and shader compile errors, waiting for the shader compile. In ...CompileMaterial.cpp.
TArray<FString> McpMaterialCompileErrors(UMaterial* Material);
bool HandleGetMaterialInfo(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleFindNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetNodeConnections(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetNodeProperties(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetStaticSwitchParameterValue(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleDeleteNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleUpdateCustomExpression(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetNodeChain(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleGetConnectedSubgraph(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleAddMaterialNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetNodePosition(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetMaterialParameter(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// Runs each {parameterName, parameterType, value | texturePath} entry through set_material_parameter
// on AssetPath under a captured reply; one result per entry, "name: why" for each that failed.
// Each entry is set without saving, and the asset is saved once after them when one applied and Shared (the call's own
// payload) does not say save false: true when that save ran and succeeded. OutChangedAssetPath, when given, takes the
// assetPath the first entry that applied replied with.
bool ApplyMaterialParameterList(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& AssetPath, const TArray<TSharedPtr<FJsonValue>>& Entries, const TSharedPtr<FJsonObject>& Shared, TSharedPtr<FMcpBridgeWebSocket> Socket, TArray<TSharedPtr<FJsonValue>>& OutResults, TArray<FString>& OutFailed, FString* OutChangedAssetPath = nullptr);
// build_material_graph: runs each additive step through RunStep (the subsystem's
// own manage_material_authoring entry) with its reply captured, then compiles and saves once.
bool HandleBuildMaterialGraph(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<void(const FString&, const TSharedPtr<FJsonObject>&)> RunStep);
bool HandleSetTwoSided(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleSetMaterialUsage(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
// The material or material instance at assetPath that a property setter edits; refuses (and answers) a missing one,
// a material function and engine content, returning null.
UMaterialInterface* LoadPropertyTarget(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                                       TSharedPtr<FMcpBridgeWebSocket> Socket, FString& OutPath);
// Recompile, save unless save is false, and start the reply with saved and instanceOverride.
TSharedPtr<FJsonObject> FinishPropertyEdit(const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, UMaterialInterface* Target);
}

// The caller's path through SanitizeProjectRelativePath, in place; false after refusing it (McpPathRefusalMessage
// with Label, INVALID_PATH). Every path a material handler loads goes through this first.
inline bool SanitizeMaterialPathOrReply(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                        const TSharedPtr<FMcpBridgeWebSocket>& Socket, const TCHAR* Label, FString& InOutPath)
{
  const FString Safe = SanitizeProjectRelativePath(InOutPath);
  if (Safe.IsEmpty()) {
    Bridge->SendAutomationError(Socket, RequestId, McpPathRefusalMessage(Label, InOutPath), TEXT("INVALID_PATH"));
    return false;
  }
  InOutPath = Safe;
  return true;
}

// Engine content is shared by every project on this engine and its save is refused, so a material edit refuses an engine
// material, function or instance before it changes anything (ENGINE_CONTENT): it changed the asset in memory for the
// rest of the session and answered saved false. True after replying; false for a null Asset.
inline bool McpRefuseEngineMaterialEdit(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                        const TSharedPtr<FMcpBridgeWebSocket>& Socket, const UObject* Asset)
{
  if (!Asset || !McpSafeOperations::IsEngineContentPackage(Asset->GetOutermost()->GetName())) {
    return false;
  }
  Bridge->SendAutomationError(Socket, RequestId,
      TEXT("Engine content is not changed: duplicate the material into /Game and edit the copy."), TEXT("ENGINE_CONTENT"));
  return true;
}

// A node or pin name from the payload, by the field it came in.
struct FMcpMaterialNameField { const TCHAR* Field; const FString& Value; };

// Refuses the request when one of Names holds a NUL (INVALID_ARGUMENT, naming the field). The graph lookups read a name
// only up to a NUL (IsNumeric and Atoi, FName, a compare with a literal), so the part before it matched: a source pin of
// "1" and a NUL wired output 1, an input of "Metallic" and a NUL wired Metallic, a node of "Main" and a NUL meant the
// material output. No node or pin name holds a NUL. True after replying.
inline bool McpRefuseNameHoldingNul(UEngineWireSubsystem* Bridge, const FString& RequestId,
                                    const TSharedPtr<FMcpBridgeWebSocket>& Socket, std::initializer_list<FMcpMaterialNameField> Names)
{
  for (const FMcpMaterialNameField& Name : Names) {
    if (Name.Value.Len() != FCString::Strlen(*Name.Value)) {
      Bridge->SendAutomationError(Socket, RequestId,
          FString::Printf(TEXT("%s holds a NUL character: no node or pin name has one."), Name.Field), TEXT("INVALID_ARGUMENT"));
      return true;
    }
  }
  return false;
}

// The payload's material or material function (assetPath, else materialPath) loaded after the path check.
// Declares Material*, Function*, HostOuter (whichever is non-null), and X/Y.
// Exactly one of {Material, Function} will be non-null on success.
#define LOAD_MATERIAL_OR_FUNCTION_OR_RETURN()                                  \
  FString AssetPath = McpGetFirstStringField(Payload, {TEXT("assetPath"), TEXT("materialPath")}); \
  if (AssetPath.IsEmpty()) {                                                   \
    Bridge->SendAutomationError(Socket, RequestId, TEXT("Missing 'assetPath' or 'materialPath'."), \
                        TEXT("INVALID_ARGUMENT"));                             \
    return true;                                                               \
  }                                                                            \
  if (!SanitizeMaterialPathOrReply(Bridge, RequestId, Socket, TEXT("path"), AssetPath))  \
    return true;                                              \
  UMaterial *Material = nullptr;                                               \
  UMaterialFunction *Function = nullptr;                                       \
  LoadMaterialOrFunction(AssetPath, Material, Function);                       \
  if (!Material && !Function) {                                                \
    Bridge->SendAutomationError(Socket, RequestId,                                     \
                        TEXT("Could not load Material or Material Function."),\
                        TEXT("ASSET_NOT_FOUND"));                              \
    return true;                                                               \
  }                                                                            \
  UObject *HostOuter = Material ? static_cast<UObject*>(Material)              \
                                 : static_cast<UObject*>(Function);            \
  float X = 0.0f, Y = 0.0f;                                                    \
  if (!Payload->TryGetNumberField(TEXT("x"), X))                               \
    Payload->TryGetNumberField(TEXT("posX"), X);                               \
  if (!Payload->TryGetNumberField(TEXT("y"), Y))                               \
    Payload->TryGetNumberField(TEXT("posY"), Y)

// LOAD_MATERIAL_OR_FUNCTION_OR_RETURN for an edit: engine content is refused (McpRefuseEngineMaterialEdit), and the
// edit is one undo step from here to the end of the handler (FMcpMaterialEditStep).
#define LOAD_EDITABLE_MATERIAL_OR_FUNCTION_OR_RETURN()                         \
  LOAD_MATERIAL_OR_FUNCTION_OR_RETURN();                                       \
  if (McpRefuseEngineMaterialEdit(Bridge, RequestId, Socket, HostOuter))       \
    return true;                                                               \
  const FMcpMaterialEditStep MaterialEditStep(HostOuter, Payload)

// Find an expression in either container by GUID / name / parameter name.
#define FIND_EXPR_IN_HOST(NodeIdOrName)                                      \
    (Material ? FindExpressionByIdOrName(Material, (NodeIdOrName))             \
              : FindExpressionByIdOrNameInFunction(Function, (NodeIdOrName)))

// Recompiles an edited material or function and marks it dirty, unless the edit is a step of build_material_graph (its
// reply is captured): that batch ends with one compile_material, and a recompile per step translated the half-built
// graph and logged it as a failure on the receipt ("Custom material X missing input 20 (OP)" before the connect feeding it).
inline void McpFinishMaterialEdit(const FString &RequestId, UObject *Host) {
  if (Host && !FMcpResponseCaptureRegistry::Get().IsBatchStep(RequestId)) { McpRecompileMaterialHost(Host); }
  if (Host) { Host->MarkPackageDirty(); }
}

// Finalize edits for either container.
#define FINALIZE_HOST() McpFinishMaterialEdit(RequestId, Material ? static_cast<UObject *>(Material) : static_cast<UObject *>(Function))

// The reply to an edit of the loaded material or function. It names the host, so the receipt
// lists it as changed; update_custom_expression and connect_nodes answered with changes: [].
inline TSharedPtr<FJsonObject> McpMaterialHostResult(UObject *Host) {
  TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
  McpHandlerUtils::AddVerification(Result, Host);
  return Result;
}

// Stable node ID: use UObject name (e.g. "MaterialExpressionCustom_0")
// which is unique within an asset and immune to GUID duplication.
// Responses also include "guid" for backwards compatibility.
#define MCP_NODE_ID(Expr) ((Expr)->GetName())

/**
 * Estimated on-graph extent of a material expression.
 *
 * Slate decides the real size when the material editor draws, so it does not
 * exist on this path. Callers still place expressions by MaterialExpressionEditorX/Y,
 * and with no size back from the tool consecutive parameter nodes stack on top
 * of one another. Estimated from connector count plus an allowance for the
 * inline default-value widget a parameter node draws (a vector parameter's
 * colour swatch is much taller than a scalar's number box).
 */
inline void EstimateMaterialNodeExtent(UMaterialExpression *Expr, float &OutWidth, float &OutHeight) {
  OutWidth = 200.0f;
  OutHeight = 64.0f;
  if (!Expr) {
    return;
  }
  const int32 InputCount = McpCountMaterialInputs(Expr);
  const int32 OutputCount = Expr->GetOutputs().Num();
  const int32 Rows = FMath::Max(InputCount, OutputCount);
  OutHeight = 48.0f + Rows * 26.0f;

  // Parameter nodes draw their default value inline under the title.
  if (Expr->IsA<UMaterialExpressionVectorParameter>()) {
    OutHeight += 118.0f; // colour swatch
  } else if (Expr->IsA<UMaterialExpressionScalarParameter>() ||
             Expr->IsA<UMaterialExpressionStaticBoolParameter>()) {
    OutHeight += 34.0f; // single value row
  }

  // The title the editor draws (a parameter's name, "Multiply"), not the object name: that ran
  // "MaterialExpressionTextureSampleParameter2D_0" to 408 px, and nodes the batch set 400 apart read as overlapping.
  TArray<FString> Captions;
  Expr->GetCaption(Captions);
  int32 Longest = 0;
  for (const FString &Line : Captions) { Longest = FMath::Max(Longest, Line.Len()); }
  OutWidth = FMath::Max(200.0f, Longest * 8.0f + 56.0f);
}

/**
 * Adds posX/posY and the estimated extent to a material node result, plus an
 * overlap warning naming the expressions the new node was dropped on top of.
 * Returns the warning text (empty when the placement is clear).
 */
inline FString AddMaterialNodePlacementFields(const TSharedPtr<FJsonObject> &Result,
                                              UMaterial *Material,
                                              UMaterialExpression *NewExpr) {
  if (!Result.IsValid() || !NewExpr) {
    return FString();
  }
  float NewWidth = 0.0f;
  float NewHeight = 0.0f;
  EstimateMaterialNodeExtent(NewExpr, NewWidth, NewHeight);
  const float NewLeft = static_cast<float>(NewExpr->MaterialExpressionEditorX);
  const float NewTop = static_cast<float>(NewExpr->MaterialExpressionEditorY);
  Result->SetNumberField(TEXT("posX"), NewExpr->MaterialExpressionEditorX);
  Result->SetNumberField(TEXT("posY"), NewExpr->MaterialExpressionEditorY);
  Result->SetNumberField(TEXT("estimatedWidth"), NewWidth);
  Result->SetNumberField(TEXT("estimatedHeight"), NewHeight);

  // Overlap is only computed for a base material; a material function's
  // expression list is reached differently and is left unchecked rather than
  // reported wrongly.
  if (!Material) {
    return FString();
  }

  TArray<FString> Overlapping;
  for (UMaterialExpression *Other : MCP_GET_MATERIAL_EXPRESSIONS(Material)) {
    if (!Other || Other == NewExpr) {
      continue;
    }
    float OtherWidth = 0.0f;
    float OtherHeight = 0.0f;
    EstimateMaterialNodeExtent(Other, OtherWidth, OtherHeight);
    const float OtherLeft = static_cast<float>(Other->MaterialExpressionEditorX);
    const float OtherTop = static_cast<float>(Other->MaterialExpressionEditorY);
    const bool bSeparated = NewLeft + NewWidth <= OtherLeft ||
                            OtherLeft + OtherWidth <= NewLeft ||
                            NewTop + NewHeight <= OtherTop ||
                            OtherTop + OtherHeight <= NewTop;
    if (!bSeparated) {
      Overlapping.Add(Other->GetName());
    }
  }
  if (Overlapping.Num() == 0) {
    return FString();
  }

  TArray<TSharedPtr<FJsonValue>> OverlapValues = McpHandlerUtils::ToJsonStringArray(Overlapping);
  Result->SetArrayField(TEXT("overlappingNodes"), OverlapValues);
  const FString Warning = FString::Printf(
      TEXT("Node placed at (%d, %d) overlaps %d existing node(s): %s. Estimated ")
      TEXT("size is %.0fx%.0f; offset the next node by at least that height."),
      NewExpr->MaterialExpressionEditorX, NewExpr->MaterialExpressionEditorY,
      Overlapping.Num(), *FString::Join(Overlapping, TEXT(", ")), NewWidth, NewHeight);
  Result->SetStringField(TEXT("placementWarning"), Warning);
  return Warning;
}

