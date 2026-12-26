// Copyright (c) 2025 EngineWire Contributors
//
// make_customizable_object's graph, authored as the Customizable Object editor does it: nodes of the editor's own
// classes placed on the object's source graph with their pins allocated, their settings written as the details panel
// writes them, and wired through the graph schema, which refuses a connection the editor would refuse.

#include "Mutable/McpMutable.h"
#include "Core/Compatibility/McpVersionCompatibility.h"

#if MCP_HAS_MUTABLE
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphSchema.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "MuCO/CustomizableObject.h"
#include "MuCOE/EdGraphSchema_CustomizableObject.h"
#include "UObject/UObjectHash.h"
#include MCP_MATERIAL_DOMAIN_HEADER

namespace McpMutable
{
namespace
{
using FSchema = UEdGraphSchema_CustomizableObject;

UEdGraphNode* AddNode(UEdGraph& Graph, const TCHAR* Class, int32 X, int32 Y, TMap<FName, FString> Settings, FString& Error)
{
	UClass* Type = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/CustomizableObjectEditor.%s"), Class));
	if (!Type || !Type->IsChildOf<UEdGraphNode>())
	{
		Error = FString::Printf(TEXT("This engine's Mutable editor has no %s node."), Class);
		return nullptr;
	}
	UEdGraphNode* Node = NewObject<UEdGraphNode>(&Graph, Type, NAME_None, RF_Transactional);
	for (const TPair<FName, FString>& Setting : Settings)
	{
		const FProperty* Property = Type->FindPropertyByName(Setting.Key);
		if (!Property || !Property->ImportText_Direct(*Setting.Value, Property->ContainerPtrToValuePtr<void>(Node), Node, PPF_None))
		{
			Error = FString::Printf(TEXT("The %s node does not take %s = %s."), Class, *Setting.Key.ToString(), *Setting.Value);
			return nullptr;
		}
	}
	Graph.AddNode(Node, true, false);
	Node->CreateNewGuid();
	Node->PostPlacedNewNode();
	Node->AllocateDefaultPins();
	Node->NodePosX = X;
	Node->NodePosY = Y;
	return Node;
}

UEdGraphPin* PinOf(const UEdGraphNode* Node, EEdGraphPinDirection Direction, FName Category, FName Named = NAME_None)
{
	for (UEdGraphPin* Pin : Node ? Node->Pins : TArray<UEdGraphPin*>())
	{
		if (Pin->Direction == Direction && Pin->PinType.PinCategory == Category && (Named.IsNone() || Pin->PinName == Named))
		{
			return Pin;
		}
	}
	return nullptr;
}

// The node's pins as "Name (category, in/out)", to say what was there when a wire could not be made.
FString PinsOf(const UEdGraphNode* Node)
{
	TArray<FString> Out;
	for (const UEdGraphPin* Pin : Node ? Node->Pins : TArray<UEdGraphPin*>())
	{
		Out.Add(FString::Printf(TEXT("%s (%s, %s)"), *Pin->PinName.ToString(), *Pin->PinType.PinCategory.ToString(), Pin->Direction == EGPD_Input ? TEXT("in") : TEXT("out")));
	}
	return FString::Join(Out, TEXT(", "));
}

bool Link(UEdGraph& Graph, UEdGraphPin* From, UEdGraphPin* To, const TCHAR* What, FString& Error, const UEdGraphNode* FromNode, const UEdGraphNode* ToNode)
{
	if (From && To && Graph.GetSchema()->TryCreateConnection(From, To))
	{
		return true;
	}
	Error = From && To ? FString::Printf(TEXT("The graph refused to wire %s: %s"), What, *Graph.GetSchema()->CanCreateConnection(From, To).Message.ToString())
		: FString::Printf(TEXT("No pin to wire %s: [%s] to [%s]."), What, *PinsOf(FromNode), *PinsOf(ToNode));
	return false;
}
} // namespace

FString Author(UCustomizableObject& Object, USkeletalMesh& Mesh, const FString& ComponentName, const FString& MeshParameter, const FString& LookParameter,
	const TArray<TPair<FString, UMaterialInterface*>>& Looks)
{
	TArray<UObject*> Inner;
	GetObjectsWithOuter(&Object, Inner, MCP_GET_OBJECTS_NO_NESTED);
	UEdGraph* Graph = nullptr;
	for (UObject* Each : Inner)
	{
		Graph = Graph ? Graph : Cast<UEdGraph>(Each);
	}
	UEdGraphNode* Base = nullptr;
	for (UEdGraphNode* Node : Graph ? Graph->Nodes : TArray<TObjectPtr<UEdGraphNode>>())
	{
		Base = Base ? Base : (Node->GetClass()->GetName() == TEXT("CustomizableObjectNodeObject") ? Node : nullptr);
	}
	if (!Base)
	{
		return TEXT("The customizable object has no source graph with a base object node.");
	}
	FString Error;
	const FString MeshPath = Mesh.GetPathName();
	// The body: the mesh parameter's LOD 0 sections, each made a section of a mesh Mutable builds, so a material
	// chosen per instance lands on the generated mesh itself.
	UEdGraphNode* Component = AddNode(*Graph, TEXT("CONodeComponentSkeletalMesh"), -400, 0, {{TEXT("ComponentName"), ComponentName}, {TEXT("ReferenceSkeletalMesh"), MeshPath}}, Error);
	UEdGraphNode* Body = Component ? AddNode(*Graph, TEXT("CustomizableObjectNodeSkeletalMeshParameter"), -1600, 0,
		{{TEXT("ParameterName"), MeshParameter}, {TEXT("DefaultValue"), MeshPath}, {TEXT("ReferenceValue"), MeshPath}}, Error) : nullptr;
	UEdGraphNode* Make = Body ? AddNode(*Graph, TEXT("CONodeSkeletalMeshMake_V2"), -1000, 0, {}, Error) : nullptr;
	UEdGraphNode* MeshObject = Make ? AddNode(*Graph, TEXT("CONodeSkeletalMeshObjectMake"), -700, 0, {}, Error) : nullptr;
	if (!MeshObject || !Link(*Graph, PinOf(Component, EGPD_Output, FSchema::PC_Component), PinOf(Base, EGPD_Input, FSchema::PC_Component), TEXT("the component to the object"), Error, Component, Base)
		|| !Link(*Graph, PinOf(MeshObject, EGPD_Output, FSchema::PC_SkeletalMesh_Passthrough), PinOf(Component, EGPD_Input, FSchema::PC_SkeletalMesh_Passthrough), TEXT("the built mesh to the component"), Error, MeshObject, Component)
		|| !Link(*Graph, PinOf(Make, EGPD_Output, FSchema::PC_SkeletalMesh), PinOf(MeshObject, EGPD_Input, FSchema::PC_SkeletalMesh), TEXT("the mesh make to the mesh object"), Error, Make, MeshObject))
	{
		return Error;
	}
	// The look: an enum whose options switch every section between copies of it, one per look's material.
	UEdGraphNode* Choice = nullptr;
	if (!Looks.IsEmpty())
	{
		TArray<FString> Values;
		for (const TPair<FString, UMaterialInterface*>& Look : Looks)
		{
			// Escaped as the text importer reads a quoted string: a quote or backslash in a name ended it early.
			Values.Add(FString::Printf(TEXT("(Name=\"%s\")"), *Look.Key.ReplaceCharWithEscapedChar()));
		}
		Choice = AddNode(*Graph, TEXT("CustomizableObjectNodeEnumParameter"), -2000, -300,
			{{TEXT("ParameterName"), LookParameter}, {TEXT("Values"), FString::Printf(TEXT("(%s)"), *FString::Join(Values, TEXT(",")))}, {TEXT("DefaultIndex"), TEXT("0")}}, Error);
		if (!Choice)
		{
			return Error;
		}
	}
	const FSkeletalMeshRenderData* Render = Mesh.GetResourceForRendering();
	const TArray<FSkelMeshRenderSection>* Drawn = Render && !Render->LODRenderData.IsEmpty() ? &Render->LODRenderData[0].RenderSections : nullptr;
	int32 Parts = 0;
	for (UEdGraphPin* Part : TArray<UEdGraphPin*>(Body->Pins))
	{
		if (Part->Direction != EGPD_Output || Part->PinType.PinCategory != FSchema::PC_Mesh || !Part->PinName.ToString().StartsWith(TEXT("LOD 0 ")))
		{
			continue;
		}
		const int32 Y = 400 * Parts, Slot = Drawn && Drawn->IsValidIndex(Parts) ? (*Drawn)[Parts].MaterialIndex : INDEX_NONE;
		++Parts;
		// A section draws with its node's material, so the mesh's own (or the engine default where it has none) unless a look picks.
		const UMaterialInterface* Original = Mesh.GetMaterials().IsValidIndex(Slot) ? Mesh.GetMaterials()[Slot].MaterialInterface.Get() : nullptr;
		TArray<TPair<FString, const UMaterialInterface*>> Copies;
		for (const TPair<FString, UMaterialInterface*>& Look : Looks)
		{
			Copies.Emplace(Look.Key, Look.Value);
		}
		if (Copies.IsEmpty())
		{
			Copies.Emplace(FString(), Original ? Original : UMaterial::GetDefaultMaterial(MD_Surface));
		}
		UEdGraphNode* Switch = Choice ? AddNode(*Graph, TEXT("CONodeSwitch"), -1000, Y, {{TEXT("PinType"), FSchema::PC_MeshSection.ToString()}}, Error) : nullptr;
		if (Choice && (!Switch || !Link(*Graph, PinOf(Choice, EGPD_Output, FSchema::PC_Enum), PinOf(Switch, EGPD_Input, FSchema::PC_Enum), TEXT("the look parameter to a section switch"), Error, Choice, Switch)))
		{
			return Error;
		}
		if (Switch)
		{
			Switch->ReconstructNode();  // one section input per option of the enum now wired in
		}
		for (int32 Index = 0; Index < Copies.Num(); ++Index)
		{
			UEdGraphNode* Section = AddNode(*Graph, TEXT("CONodeSkeletalMeshSection"), -1300, Y + 120 * Index, {{TEXT("Material"), GetPathNameSafe(Copies[Index].Value)}}, Error);
			UEdGraphPin* Into = Switch ? PinOf(Switch, EGPD_Input, FSchema::PC_MeshSection, FName(*Copies[Index].Key)) : PinOf(Make, EGPD_Input, FSchema::PC_MeshSection);
			if (!Section || !Link(*Graph, Part, PinOf(Section, EGPD_Input, FSchema::PC_Mesh), TEXT("a mesh section to its section node"), Error, Body, Section)
				|| !Link(*Graph, PinOf(Section, EGPD_Output, FSchema::PC_MeshSection), Into, TEXT("a section to its look or LOD 0"), Error, Section, Switch ? Switch : Make))
			{
				return Error;
			}
		}
		if (Switch && !Link(*Graph, PinOf(Switch, EGPD_Output, FSchema::PC_MeshSection), PinOf(Make, EGPD_Input, FSchema::PC_MeshSection), TEXT("a section switch to LOD 0"), Error, Switch, Make))
		{
			return Error;
		}
	}
	if (Parts == 0)
	{
		return FString::Printf(TEXT("The mesh parameter shows no LOD 0 sections of %s: [%s]."), *Mesh.GetName(), *PinsOf(Body));
	}
	Object.Modify();
	Object.MarkPackageDirty();
	return FString();
}
} // namespace McpMutable
#endif
