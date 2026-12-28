#include "Domains/MaterialAuthoring/McpMatPrivate.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonNumbers.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialParameterCollection.h"

namespace McpMaterialAuthoringHandlers
{
namespace
{
// properties: {Name: value} set on the new node by its editable properties (a SceneTexture's SceneTextureId, a
// ComponentMask's R/G/B/A, a Custom node's options...), each value as the editor's text for that property (a number,
// true/false, an enum name such as PPI_PostProcessInput0). Inputs are wired, not set. Every entry is tried on a
// scratch node first, so a name the node lacks or a value that does not parse adds nothing and lists what it takes.
bool ApplyNodeProperties(UMaterialExpression* Expr, const TSharedPtr<FJsonObject>& Properties, FString& OutError)
{
  for (const auto& Entry : Properties->Values) {
    FProperty* Prop = Expr->GetClass()->FindPropertyByName(FName(*Entry.Key));
    const bool bInput = Prop && CastField<FStructProperty>(Prop) && CastField<FStructProperty>(Prop)->Struct->GetFName() == TEXT("ExpressionInput");
    if (!Prop || !Prop->HasAnyPropertyFlags(CPF_Edit) || bInput) {
      TArray<FString> Names;
      for (TFieldIterator<FProperty> It(Expr->GetClass()); It; ++It) {
        const FStructProperty* Struct = CastField<FStructProperty>(*It);
        if (It->HasAnyPropertyFlags(CPF_Edit) && It->GetOwnerClass() != UMaterialExpression::StaticClass() &&
            !(Struct && Struct->Struct->GetName().Contains(TEXT("ExpressionInput")))) { Names.Add(It->GetName()); }
      }
      OutError = FString::Printf(TEXT("properties: a %s node has no editable property '%s'%s; it takes: %s."),
          *Expr->GetClass()->GetName().RightChop(18), *Entry.Key, bInput ? TEXT(" (an input: wire it with connect_nodes)") : TEXT(""),
          Names.Num() ? *FString::Join(Names, TEXT(", ")) : TEXT("none"));
      return false;
    }
    // A list or an object is written as any property is: the types of a grass node were asked for in the editor's own text form.
    if (Entry.Value->Type == EJson::Array || Entry.Value->Type == EJson::Object) {
      FString Why;
      if (!ApplyJsonValueToProperty(Expr, Prop, Entry.Value, Why)) { OutError = FString::Printf(TEXT("properties.%s: %s"), *Entry.Key, *Why); return false; }
      continue;
    }
    FString Text;
    bool bBool = false;
    double Number = 0.0;
    if (Entry.Value->TryGetString(Text)) {}
    else if (Entry.Value->TryGetBool(bBool)) { Text = bBool ? TEXT("True") : TEXT("False"); }
    else if (Entry.Value->TryGetNumber(Number)) { Text = FString::SanitizeFloat(Number); }
    else { OutError = FString::Printf(TEXT("properties.%s has no value."), *Entry.Key); return false; }
    if (!MCP_PROPERTY_IMPORT_TEXT_IN_CONTAINER(Prop, *Text, Expr, Expr, PPF_None)) {
      OutError = FString::Printf(TEXT("properties.%s: '%s' is not a value of %s."), *Entry.Key, *Text, *Prop->GetCPPType());
      return false;
    }
  }
  return true;
}
}

bool HandleAddMaterialNode(UEngineWireSubsystem* Bridge, const FString& RequestId, const FString& SubAction, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
  if (SubAction == TEXT("add_material_node")) {
    // materialPath or assetPath, sanitized; Material or Function; HostOuter; X/Y.
    LOAD_EDITABLE_MATERIAL_OR_FUNCTION_OR_RETURN();
    const FString NodeType = McpGetFirstStringField(Payload, {TEXT("nodeType"), TEXT("type")});
    if (NodeType.IsEmpty()) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Missing 'nodeType'."), TEXT("INVALID_ARGUMENT"));
      return true;
    }

    // A node type is a MaterialExpression class name without its prefix
    // ("Lerp" -> MaterialExpressionLinearInterpolate via the alias below) or a
    // full class name/path. Aliases cover the short spellings whose class name
    // differs.
    static const TMap<FString, FString> Aliases = {
        {TEXT("ConstantVectorParameter"), TEXT("VectorParameter")},
        {TEXT("ConstantScalarParameter"), TEXT("ScalarParameter")},
        {TEXT("Float"), TEXT("Constant")}, {TEXT("Scalar"), TEXT("Constant")},
        {TEXT("ConstantVector"), TEXT("Constant3Vector")}, {TEXT("Color"), TEXT("Constant3Vector")},
        {TEXT("Vector3"), TEXT("Constant3Vector")}, {TEXT("Lerp"), TEXT("LinearInterpolate")},
        {TEXT("TexCoord"), TEXT("TextureCoordinate")}, {TEXT("VertexNormal"), TEXT("VertexNormalWS")},
        {TEXT("ReflectionVector"), TEXT("ReflectionVectorWS")}, {TEXT("StaticSwitch"), TEXT("StaticSwitchParameter")}};
    const FString* Alias = Aliases.Find(NodeType);
    const FString TypeName = Alias ? *Alias : NodeType;
    UClass *ExpressionClass = ResolveClassByName(TEXT("MaterialExpression") + TypeName);
    if (!ExpressionClass || !ExpressionClass->IsChildOf(UMaterialExpression::StaticClass())) {
      ExpressionClass = ResolveClassByName(TypeName);
    }
    if (!ExpressionClass || !ExpressionClass->IsChildOf(UMaterialExpression::StaticClass())) {
      Bridge->SendAutomationError(
          Socket, RequestId,
          FString::Printf(
              TEXT("Unknown node type: %s. Use a MaterialExpression class name without its prefix "
                   "(e.g. 'Lerp', 'TextureSample', 'ScalarParameter') or the full class name "
                   "(e.g. 'MaterialExpressionLinearInterpolate')."),
              *NodeType),
          TEXT("UNKNOWN_TYPE"));
      return true;
    }

    // A texture node (TextureObjectParameter, TextureSample...) added here had no way to
    // take its texture. Resolved before the node exists, so a path that does not load adds nothing.
    UTexture *NodeTexture = nullptr;
    FString NodeTexturePath;
    if (Payload->TryGetStringField(TEXT("texturePath"), NodeTexturePath) && !NodeTexturePath.IsEmpty()) {
      NodeTexture = Cast<UTexture>(McpLoadAsset(SanitizeProjectRelativePath(NodeTexturePath)));
      const bool bTextureNode = ExpressionClass->IsChildOf(UMaterialExpressionTextureBase::StaticClass());
      if (!NodeTexture || !bTextureNode) {
        Bridge->SendAutomationError(Socket, RequestId,
            bTextureNode ? FString::Printf(TEXT("Texture not found: %s"), *NodeTexturePath)
                         : FString::Printf(TEXT("texturePath applies to texture nodes (TextureObjectParameter, TextureSample...); %s is not one."), *NodeType),
            bTextureNode ? TEXT("ASSET_NOT_FOUND") : TEXT("INVALID_ARGUMENT"));
        return true;
      }
    }

    // parameterName is the word of the adders for one kind of parameter: dropped here, five parameters were all named Param.
    const FString ParamName = McpGetFirstStringField(Payload, {TEXT("name"), TEXT("parameterName")});

    // A CollectionParameter node reads one parameter of a Material Parameter Collection, named by `name`. Resolved
    // before the node exists, so a collection that does not load, or lacks the parameter, adds nothing.
    UMaterialParameterCollection *NodeCollection = nullptr;
    FString CollectionPath;
    if (Payload->TryGetStringField(TEXT("collectionPath"), CollectionPath) && !CollectionPath.IsEmpty()) {
      NodeCollection = Cast<UMaterialParameterCollection>(McpLoadAsset(SanitizeProjectRelativePath(CollectionPath)));
      const FName Wanted(*ParamName);
      const bool bCollectionNode = ExpressionClass->IsChildOf(UMaterialExpressionCollectionParameter::StaticClass());
      if (!bCollectionNode || !NodeCollection || !NodeCollection->GetParameterId(Wanted).IsValid()) {
        TArray<FString> Names;
        if (NodeCollection) {
          for (const FCollectionScalarParameter &Param : NodeCollection->ScalarParameters) { Names.Add(Param.ParameterName.ToString()); }
          for (const FCollectionVectorParameter &Param : NodeCollection->VectorParameters) { Names.Add(Param.ParameterName.ToString()); }
        }
        Bridge->SendAutomationError(Socket, RequestId,
            !bCollectionNode ? FString::Printf(TEXT("collectionPath applies to a CollectionParameter node; %s is not one."), *NodeType)
            : !NodeCollection ? FString::Printf(TEXT("Material Parameter Collection not found: %s"), *CollectionPath)
            : FString::Printf(TEXT("The collection has no parameter '%s' (name names it); it has: %s."), *Wanted.ToString(),
                              Names.Num() > 0 ? *FString::Join(Names, TEXT(", ")) : TEXT("none")),
            !bCollectionNode ? TEXT("INVALID_ARGUMENT") : !NodeCollection ? TEXT("ASSET_NOT_FOUND") : TEXT("PARAMETER_NOT_FOUND"));
        return true;
      }
    }

    // What defaultValue is on this node: a colour, a number, or true and false. On any other, and for a value of another
    // kind ([1, 0.5] made a colour black), it was dropped behind a success: refused before the node exists.
    const TSharedPtr<FJsonValue> Default = Payload->HasTypedField<EJson::Null>(TEXT("defaultValue")) ? nullptr : Payload->TryGetField(TEXT("defaultValue"));
    const bool bColour = ExpressionClass->IsChildOf(UMaterialExpressionConstant3Vector::StaticClass()) || ExpressionClass->IsChildOf(UMaterialExpressionVectorParameter::StaticClass());
    const bool bNumber = ExpressionClass->IsChildOf(UMaterialExpressionConstant::StaticClass()) || ExpressionClass->IsChildOf(UMaterialExpressionScalarParameter::StaticClass());
    const bool bSwitch = ExpressionClass->IsChildOf(UMaterialExpressionStaticBoolParameter::StaticClass());
    double Number = 0.0;
    if (Default.IsValid() && !(bColour ? McpIsJsonVectorValue(Default, true) : bNumber ? Default->TryGetNumber(Number) : bSwitch && Default->Type == EJson::Boolean)) {
      Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("defaultValue of a %s %s; no node was added."), *NodeType,
          bColour ? TEXT("takes [r, g, b], [r, g, b, a] or {r, g, b, a}") : bNumber ? TEXT("takes a number") : bSwitch ? TEXT("takes true or false")
          : TEXT("is not read: Constant, Constant3Vector, ScalarParameter, VectorParameter and StaticSwitchParameter have one")), TEXT("INVALID_ARGUMENT"));
      return true;
    }

    const TSharedPtr<FJsonObject>* NodeProperties = nullptr;
    if (Payload->TryGetObjectField(TEXT("properties"), NodeProperties)) {
      FString PropertyError;
      if (!ApplyNodeProperties(NewObject<UMaterialExpression>(GetTransientPackage(), ExpressionClass), *NodeProperties, PropertyError)) {
        Bridge->SendAutomationError(Socket, RequestId, PropertyError + TEXT(" No node was added."), TEXT("INVALID_ARGUMENT"));
        return true;
      }
    }

    UMaterialExpression *NewExpr = NewObject<UMaterialExpression>(
        HostOuter, ExpressionClass, NAME_None, RF_Transactional);
    if (!NewExpr) {
      Bridge->SendAutomationError(Socket, RequestId, TEXT("Failed to create expression."), TEXT("CREATE_FAILED"));
      return true;
    }

    NewExpr->MaterialExpressionEditorX = (int32)X;
    NewExpr->MaterialExpressionEditorY = (int32)Y;

    AddExpressionToContainer(Material, Function, NewExpr);

    if (!ParamName.IsEmpty()) {
      // Texture parameters are not UMaterialExpressionParameter, so the cast this used
      // left a TextureObjectParameter named "None" and no instance could override it.
      if (NewExpr->HasAParameterName()) {
        NewExpr->SetParameterName(FName(*ParamName));
      }
    }
    if (NodeTexture) {
      UMaterialExpressionTextureBase *TextureNode = CastChecked<UMaterialExpressionTextureBase>(NewExpr);
      TextureNode->Texture = NodeTexture;
      TextureNode->AutoSetSampleType();
    }
    if (NodeCollection) {
      // PostEditChange takes the parameter's id from the collection: the material reads it by id, not by name.
      CastChecked<UMaterialExpressionCollectionParameter>(NewExpr)->Collection = NodeCollection;
      NewExpr->PostEditChange();
    }

    if (Default.IsValid()) { // of a kind the node takes, as checked above
      const FLinearColor Colour = ExtractLinearColorField(Payload, TEXT("defaultValue"), FLinearColor::Black);
      if (UMaterialExpressionConstant3Vector *Constant3 = Cast<UMaterialExpressionConstant3Vector>(NewExpr)) {
        Constant3->Constant = Colour;
      } else if (UMaterialExpressionVectorParameter *Vector = Cast<UMaterialExpressionVectorParameter>(NewExpr)) {
        Vector->DefaultValue = Colour;
      } else if (UMaterialExpressionConstant *Constant = Cast<UMaterialExpressionConstant>(NewExpr)) {
        Constant->R = static_cast<float>(Number);
      } else if (UMaterialExpressionScalarParameter *Scalar = Cast<UMaterialExpressionScalarParameter>(NewExpr)) {
        Scalar->DefaultValue = static_cast<float>(Number);
      } else if (UMaterialExpressionStaticBoolParameter *Switch = Cast<UMaterialExpressionStaticBoolParameter>(NewExpr)) {
        Switch->DefaultValue = Default->AsBool();
      }
      NewExpr->PostEditChange();
    }

    if (NodeProperties) {
      FString PropertyError;
      ApplyNodeProperties(NewExpr, *NodeProperties, PropertyError);
      NewExpr->PostEditChange();
    }

    McpFinishMaterialEdit(RequestId, HostOuter);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("nodeId"), MCP_NODE_ID(NewExpr));
    // Placement telemetry was emitted only by the parameter-adding variants, so
    // the documented overlappingNodes / placementWarning detection could never
    // fire for the node kinds a caller stacks in a loop.
    AddMaterialNodePlacementFields(Result, Material, NewExpr);
    Result->SetStringField(TEXT("assetPath"), AssetPath);
    Result->SetStringField(TEXT("nodeType"), NodeType);
    Result->SetBoolField(TEXT("nodeAdded"), true);

    Bridge->SendAutomationResponse(Socket, RequestId, true,
                           FString::Printf(TEXT("Material node '%s' added."), *NodeType), Result);
    return true;
  }

  return false;
}
}
