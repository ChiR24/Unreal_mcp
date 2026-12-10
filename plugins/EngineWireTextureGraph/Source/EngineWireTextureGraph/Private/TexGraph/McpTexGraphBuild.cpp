// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraphEngine.h"

#if MCP_HAS_TEXTURE_GRAPH
#include "Dom/JsonObject.h"
#include "Expressions/Output/TG_Expression_Output.h"
#include "Expressions/TG_Expression.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Misc/PackageName.h"
#include "TG_Graph.h"
#include "TG_Node.h"
#include "TG_Pin.h"
#include "TextureGraph.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace McpTexGraph
{
namespace
{
FString Types()
{
	TArray<FString> Names;
	for (TObjectIterator<UClass> It; It; ++It)
		if (It->IsChildOf(UTG_Expression::StaticClass()) && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
			Names.Add(It->GetName().Replace(TEXT("TG_Expression_"), TEXT("")));
	Names.Sort();
	return FString::Join(Names, TEXT(", "));
}

FString Pins(const UTG_Node* Node)
{
	TArray<const UTG_Pin*> All;
	Node->GetInputPins(All);
	TArray<FString> Names;
	for (const UTG_Pin* P : All) Names.Add(P->GetArgumentName().ToString());
	return FString::Join(Names, TEXT(", "));
}

const UTG_Pin* FirstOutput(const UTG_Node* Node)
{
	TArray<const UTG_Pin*> Outs;
	Node->GetOutputPins(Outs);
	return Outs.Num() ? Outs[0] : nullptr;
}

/** A literal into a pin: enums by name, assets by path (loaded first), the rest as the pin's own text. */
bool SetParam(UTG_Node* Node, const FString& Key, const FString& Text, FString& Code, FString& Why)
{
	UTG_Pin* Pin = Node->GetPin(FName(*Key));
	if (!Pin || Pin->IsOutput())
	{
		Code = TEXT("UNKNOWN_PIN");
		Why = FString::Printf(TEXT("%s has no input or setting '%s' (it has %s)"), *Node->GetNodeName().ToString(), *Key, *Pins(Node));
		return false;
	}
	FString Value = Text;
	const FProperty* Property = Pin->GetExpressionProperty();
	const UEnum* Enum = nullptr;
	if (const FEnumProperty* E = CastField<FEnumProperty>(Property)) Enum = E->GetEnum();
	if (const FByteProperty* B = CastField<FByteProperty>(Property)) Enum = B->Enum;
	if (Enum && Enum->GetValueByNameString(Value) == INDEX_NONE)
	{
		TArray<FString> Names;
		for (int32 I = 0; I + 1 < Enum->NumEnums(); ++I) Names.Add(Enum->GetNameStringByIndex(I));
		Code = TEXT("INVALID_ARGUMENT");
		Why = FString::Printf(TEXT("%s.%s: '%s' is not one of %s"), *Node->GetNodeName().ToString(), *Key, *Value, *FString::Join(Names, TEXT(", ")));
		return false;
	}
	if (CastField<FObjectPropertyBase>(Property))
	{
		if (!Value.Contains(TEXT("."))) Value = Value + TEXT(".") + FPackageName::GetShortName(Value);
		if (!FSoftObjectPath(Value).TryLoad())
		{
			Code = TEXT("ASSET_NOT_FOUND");
			Why = FString::Printf(TEXT("%s.%s: no asset at %s"), *Node->GetNodeName().ToString(), *Key, *Value);
			return false;
		}
	}
	Pin->FromString(Value);
	return true;
}

/** Export settings onto an output: size (a power of two, 8 to 8192), format and colour space by name. */
bool SetOutput(UTG_Node* Node, const FNodeSpec& Spec, const FString& Folder, const FString& Graph, FString& Code, FString& Why)
{
	UTG_Expression_Output* Output = Cast<UTG_Expression_Output>(Node->GetExpression());
	// InitializeOutputSettings names the output "Output" again, so the name is given after it.
	Output->InitializeOutputSettings();
	Output->SetTitleName(FName(*Spec.OutputName));
	FTG_OutputSettings Settings = Output->OutputSettings;
	Settings.OutputName = Output->GetTitleName();
	Settings.FolderPath = FName(*Folder);
	Settings.BaseName = FName(*FString::Printf(TEXT("T_%s_%s"), *Graph, *Spec.OutputName));
	const TSharedPtr<FJsonObject>& S = Spec.Settings;
	double Size = 0.0;
	for (const TCHAR* Axis : {TEXT("width"), TEXT("height")})
		if (S.IsValid() && S->TryGetNumberField(Axis, Size))
		{
			const int32 N = int32(Size);
			if (N < 8 || N > 8192 || !FMath::IsPowerOfTwo(N))
			{
				Code = TEXT("INVALID_ARGUMENT");
				Why = FString::Printf(TEXT("%s settings.%s %d: a power of two from 8 to 8192"), *Spec.Id, Axis, N);
				return false;
			}
			(FCString::Strcmp(Axis, TEXT("width")) == 0 ? Settings.Width : Settings.Height) = EResolution(N);
		}
	FString Format;
	if (S.IsValid() && S->TryGetStringField(TEXT("format"), Format))
	{
		const int64 V = StaticEnum<ETG_TextureFormat>()->GetValueByNameString(Format);
		if (V == INDEX_NONE)
		{
			Code = TEXT("INVALID_ARGUMENT");
			Why = FString::Printf(TEXT("%s settings.format '%s' is no texture graph format"), *Spec.Id, *Format);
			return false;
		}
		Settings.TextureFormat = ETG_TextureFormat(V);
	}
	bool bSrgb = false;
	if (S.IsValid() && S->TryGetBoolField(TEXT("srgb"), bSrgb)) Settings.bSRGB = bSrgb;
	Settings.bShouldExport = true;
	UTG_Pin* Pin = Node->GetPin(GET_MEMBER_NAME_CHECKED(UTG_Expression_Output, OutputSettings));
	return Pin && Pin->SetValue<FTG_OutputSettings>(Settings);
}
} // namespace

bool Build(const FCompiled& Compiled, const FString& AssetPath, const FString& ExportFolder, FBuilt& Out, FString& Code, FString& Why)
{
	const FString Name = FPackageName::GetShortName(AssetPath);
	TMap<FString, UClass*> Classes;
	for (const FNodeSpec& Spec : Compiled.Order)
	{
		UClass* Class = FindFirstObject<UClass>(*(TEXT("TG_Expression_") + Spec.Type), EFindFirstObjectOptions::NativeFirst);
		if (!Class || !Class->IsChildOf(UTG_Expression::StaticClass()) || Class->HasAnyClassFlags(CLASS_Abstract))
		{
			Code = TEXT("UNKNOWN_TYPE");
			Why = FString::Printf(TEXT("%s: '%s' is no Texture Graph node type (types: %s)"), *Spec.Id, *Spec.Type, *Types());
			return false;
		}
		Classes.Add(Spec.Id, Class);
	}
	UTextureGraph* Graph = LoadObject<UTextureGraph>(nullptr, *(AssetPath + TEXT(".") + Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Graph && FPackageName::DoesPackageExist(AssetPath))
	{
		Code = TEXT("ASSET_EXISTS");
		Why = FString::Printf(TEXT("%s holds an asset that is not a texture graph; it is not replaced"), *AssetPath);
		return false;
	}
	Out.bReplaced = Graph != nullptr;
	if (!Graph)
	{
		UPackage* Package = McpCreatePackageForNewAsset(AssetPath, Why, Code);
		if (!Package) return false;
		Graph = NewObject<UTextureGraph>(Package, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		Graph->Construct(Name);
	}
	Graph->Modify();
	// Every node the graph held (the default output of a new one, the old graph of a replaced one) goes first.
	TArray<UTG_Node*> Old;
	Graph->Graph()->ForEachNodes([&](const UTG_Node* Node, uint32) { if (Node) Old.Add(const_cast<UTG_Node*>(Node)); });
	for (UTG_Node* Node : Old) Graph->Graph()->RemoveNode(Node);
	for (const FNodeSpec& Spec : Compiled.Order)
	{
		UTG_Node* Node = Graph->Graph()->CreateExpressionNode(Classes[Spec.Id]);
		Out.Nodes.Add(Spec.Id, Node);
		if (Spec.IsOutput() && !SetOutput(Node, Spec, ExportFolder, Name, Code, Why)) return false;
		for (const auto& P : Spec.Params)
		{
			if (!SetParam(Node, P.Key, P.Value, Code, Why)) return false;
			Out.Params.Add({Spec.Id + TEXT(".") + P.Key, P.Value});
		}
		for (const auto& In : Spec.Inputs)
		{
			UTG_Node* From = Out.Nodes[In.Value.Node];
			UTG_Pin* To = Node->GetPin(FName(*In.Key));
			const UTG_Pin* Source = In.Value.Pin.IsEmpty() ? FirstOutput(From) : From->GetPin(FName(*In.Value.Pin));
			if (!To || To->IsOutput() || !Source || !Source->IsOutput())
			{
				Code = TEXT("UNKNOWN_PIN");
				Why = !To || To->IsOutput() ? FString::Printf(TEXT("%s has no input '%s' (it has %s)"), *Spec.Id, *In.Key, *Pins(Node))
										  : FString::Printf(TEXT("%s has no output '%s'"), *In.Value.Node, *In.Value.Pin);
				return false;
			}
			FName Converter;
			if (!UTG_Graph::ArePinsCompatible(Source, To, Converter) || !Graph->Graph()->Connect(*From, Source->GetArgumentName(), *Node, To->GetArgumentName()))
			{
				Code = TEXT("TYPE_MISMATCH");
				Why = FString::Printf(TEXT("%s.%s (%s) cannot feed %s.%s (%s)"), *In.Value.Node, *Source->GetArgumentName().ToString(), *Source->GetArgumentCPPTypeName().ToString(), *Spec.Id, *In.Key,
					*To->GetArgumentCPPTypeName().ToString());
				return false;
			}
			Out.Edges.Add(FString::Printf(TEXT("%s.%s->%s.%s"), *In.Value.Node, *Source->GetArgumentName().ToString(), *Spec.Id, *To->GetArgumentName().ToString()));
		}
	}
	Graph->MarkPackageDirty();
	Out.Asset = Graph;
	return true;
}
} // namespace McpTexGraph
#endif
