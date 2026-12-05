// Copyright (c) 2025 EngineWire Contributors
//
// Shared parents (McpMaterialSharedParent.h): a member's values at the parameter sites, and the ops that make the parent.

#include "Domains/AssetWorkflow/EGraph/Instance/McpMaterialSharedParent.h"

#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphLowerer.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphOps.h"
#include "Domains/AssetWorkflow/EGraph/McpMaterialEGraphWriter.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

namespace McpMaterialEGraph
{
TArray<double> MemberValue(const FSharedParameter& Parameter, const TMap<int32, double>& Values)
{
	TArray<double> Out = Parameter.Default;
	for (int32 Index = 0; Index < Parameter.Sites.Num(); ++Index)
	{
		if (const double* Value = Parameter.Sites[Index] == INDEX_NONE ? nullptr : Values.Find(Parameter.Sites[Index]))
		{
			Out[Index] = *Value;
		}
	}
	return Out;
}

bool ParentOps(const FMcpIrGraph& Ir, const FSitePattern& Pattern, const TSet<int32>& Varying, TArray<FSharedParameter>& OutParameters,
	TArray<FMcpIrOp>& OutOps, FString& OutError)
{
	TSet<FString> Names;
	for (const FMcpIrNode& Node : Ir.Nodes)
	{
		if (const FString* Name = Node.Props.Find(TEXT("ParameterName")))
		{
			Names.Add(*Name);
		}
	}
	auto Unique = [&Names](const FString& Base)
	{
		FString Name = Base;
		for (int32 Suffix = 2; Names.Contains(Name); ++Suffix)
		{
			Name = FString::Printf(TEXT("%s %d"), *Base, Suffix);
		}
		Names.Add(Name);
		return Name;
	};
	auto Op = [&OutOps](EMcpIrOp Kind, const FString& Node, const FString& Pin = FString(), const FString& Value = FString())
	{
		FMcpIrOp& Made = OutOps.AddDefaulted_GetRef();
		Made.Op = Kind;
		Made.Graph = TEXT("Expressions");
		Made.Node = Node;
		Made.Pin = Pin;
		Made.Value = Value;
		return &Made;
	};
	auto Connect = [&OutOps](const FString& From, const FString& FromPin, const FString& To, const FString& ToPin)
	{
		FMcpIrOp& Made = OutOps.AddDefaulted_GetRef();
		Made.Op = EMcpIrOp::Connect;
		Made.Graph = TEXT("Expressions");
		Made.Node = From;
		Made.Pin = FromPin;
		Made.ToNode = To;
		Made.ToPin = ToPin;
	};
	auto Short = [](const FString& Kind)
	{
		FString Class = ClassOf(Kind);
		Class.RemoveFromStart(TEXT("MaterialExpression"));
		return Class;
	};

	// The sites of each constant expression (by node), and each unwired input's site.
	TMap<FString, TArray<int32>> ByNode;
	for (int32 Site = 0; Site < Pattern.Sites.Num(); ++Site)
	{
		const FConstantSite& Place = Pattern.Sites[Site];
		ByNode.FindOrAdd(Place.Pin.IsEmpty() ? Place.Node : Place.Node + TEXT("|") + Place.Pin).Add(Site);
	}
	int32 Fresh = 0;
	for (const TPair<FString, TArray<int32>>& Item : ByNode)
	{
		bool bAny = false;
		for (int32 Site : Item.Value)
		{
			bAny |= Varying.Contains(Site);
		}
		if (!bAny)
		{
			continue;
		}
		const FConstantSite& First = Pattern.Sites[Item.Value[0]];
		const FMcpIrNode* Node = Ir.FindNode(First.Node);
		if (!Node)
		{
			OutError = FString::Printf(TEXT("no expression %s in the parent"), *First.Node);
			return false;
		}
		const FString Class = ClassOf(Node->Kind);
		const FString Id = FString::Printf(TEXT("shared%d"), Fresh++);
		FSharedParameter& Parameter = OutParameters.AddDefaulted_GetRef();
		Parameter.Node = First.Node;
		Parameter.Pin = First.Pin;
		const bool bVector = First.Pin.IsEmpty() && Class != TEXT("MaterialExpressionConstant");
		Parameter.bVector = bVector;
		const FVector2D At = Node->Position + (First.Pin.IsEmpty() ? FVector2D::ZeroVector : FVector2D(-220.0, 0.0));
		if (!bVector)
		{
			Parameter.Name = Unique(First.Pin.IsEmpty() ? TEXT("Constant") : Short(Node->Kind) + TEXT(" ") + First.Pin);
			Parameter.Sites = {Item.Value[0]};
			Parameter.Default = {First.Value};
			Op(EMcpIrOp::AddNode, Id)->Kind = TEXT("MaterialExpressionScalarParameter");
			OutOps.Last().Position = At;
			Op(EMcpIrOp::SetProp, Id, TEXT("ParameterName"), Parameter.Name);
			Op(EMcpIrOp::SetProp, Id, TEXT("DefaultValue"), FloatText(First.Value));
			if (First.Pin.IsEmpty())
			{
				for (const FMcpIrEdge& Edge : Ir.Edges)
				{
					if (Edge.FromNode == First.Node)
					{
						Connect(Id, FString(), Edge.ToNode, Edge.ToPin);
					}
				}
				Op(EMcpIrOp::RemoveNode, First.Node);
			}
			else
			{
				Connect(Id, FString(), First.Node, First.Pin);
			}
			continue;
		}
		// A constant vector: one vector parameter, its components the node's values where no site was read.
		const bool bTwo = Class == TEXT("MaterialExpressionConstant2Vector");
		const TArray<double> Color = bTwo ? TArray<double>{FLowerer::Prop(*Node, TEXT("R"), 0.0), FLowerer::Prop(*Node, TEXT("G"), 0.0), 0.0, 1.0}
										  : FLowerer::Color(*Node, TEXT("Constant"));
		Parameter.Name = Unique(Short(Node->Kind));
		Parameter.Default = Color;
		Parameter.Sites.Init(INDEX_NONE, 4);
		for (int32 Site : Item.Value)
		{
			const FConstantSite& Place = Pattern.Sites[Site];
			const int32 Component = bTwo ? (Place.Prop == TEXT("G") ? 1 : 0) : Place.Component;
			Parameter.Sites[Component] = Site;
		}
		Op(EMcpIrOp::AddNode, Id)->Kind = TEXT("MaterialExpressionVectorParameter");
		OutOps.Last().Position = At;
		Op(EMcpIrOp::SetProp, Id, TEXT("ParameterName"), Parameter.Name);
		Op(EMcpIrOp::SetProp, Id, TEXT("DefaultValue"), FString::Printf(TEXT("(R=%s,G=%s,B=%s,A=%s)"), *FloatText(Color[0]), *FloatText(Color[1]),
			*FloatText(Color[2]), *FloatText(Color[3])));
		FString MaskId, AppendId, RgbPin, AlphaPin;
		UClass* ConstantClass = McpGraphIr::FindClass(Class, UMaterialExpression::StaticClass());
		VectorParameterPin({true, true, true, false}, RgbPin);
		VectorParameterPin({false, false, false, true}, AlphaPin);
		for (const FMcpIrEdge& Edge : Ir.Edges)
		{
			if (Edge.FromNode != First.Node)
			{
				continue;
			}
			// Each edge from the constant is taken from the parameter output with the same components: a Constant2Vector's RG
			// through a mask of the parameter's RGB, and a whole float4 where the parameter has no RGBA output (5.0) as its
			// RGB appended with its A.
			FComponents Wanted;
			FString Pin;
			if (!ConstantClass || !OutputComponents(*ConstantClass, Edge.FromPin, Wanted))
			{
				OutError = FString::Printf(TEXT("%s has no output %s"), *Class, *Edge.FromPin);
				return false;
			}
			if (VectorParameterPin(Wanted, Pin))
			{
				Connect(Id, Pin, Edge.ToNode, Edge.ToPin);
				continue;
			}
			const bool bRg = Wanted == FComponents{true, true, false, false};
			if ((!bRg && !(Wanted == FComponents{true, true, true, true})) || RgbPin.IsEmpty() || AlphaPin.IsEmpty())
			{
				OutError = FString::Printf(TEXT("a vector parameter has no output for %s.%s"), *Class, *Edge.FromPin);
				return false;
			}
			if (!bRg)
			{
				if (AppendId.IsEmpty())
				{
					AppendId = Id + TEXT("rgba");
					Op(EMcpIrOp::AddNode, AppendId)->Kind = TEXT("MaterialExpressionAppendVector");
					OutOps.Last().Position = At + FVector2D(160.0, 0.0);
					Connect(Id, RgbPin, AppendId, TEXT("A"));
					Connect(Id, AlphaPin, AppendId, TEXT("B"));
				}
				Connect(AppendId, FString(), Edge.ToNode, Edge.ToPin);
				continue;
			}
			if (MaskId.IsEmpty())
			{
				MaskId = Id + TEXT("rg");
				Op(EMcpIrOp::AddNode, MaskId)->Kind = TEXT("MaterialExpressionComponentMask");
				OutOps.Last().Position = At + FVector2D(160.0, 0.0);
				for (const TCHAR* Letter : {TEXT("R"), TEXT("G")})
				{
					Op(EMcpIrOp::SetProp, MaskId, Letter, TEXT("True"));
				}
				for (const TCHAR* Letter : {TEXT("B"), TEXT("A")})
				{
					Op(EMcpIrOp::SetProp, MaskId, Letter, TEXT("False"));
				}
				Connect(Id, RgbPin, MaskId, FString());
			}
			Connect(MaskId, FString(), Edge.ToNode, Edge.ToPin);
		}
		Op(EMcpIrOp::RemoveNode, First.Node);
	}
	return true;
}
} // namespace McpMaterialEGraph
