// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrCore.h"

#include "Dom/JsonValue.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

namespace McpGraphIr
{
namespace
{
const TCHAR* const OpNames[] = {TEXT("add_node"), TEXT("remove_node"), TEXT("connect"), TEXT("disconnect"),
	TEXT("set_default"), TEXT("set_prop"), TEXT("move_node")};

TArray<TSharedPtr<FJsonValue>> Position(const FVector2D& At)
{
	return {MakeShared<FJsonValueNumber>(At.X), MakeShared<FJsonValueNumber>(At.Y)};
}

FVector2D ReadPosition(const TSharedPtr<FJsonObject>& Json)
{
	const TArray<TSharedPtr<FJsonValue>>* At = nullptr;
	if (Json->TryGetArrayField(TEXT("position"), At) && At && At->Num() == 2)
	{
		return FVector2D((*At)[0]->AsNumber(), (*At)[1]->AsNumber());
	}
	return FVector2D::ZeroVector;
}

FString Str(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
{
	FString Value;
	Json->TryGetStringField(Field, Value);
	return Value;
}
} // namespace

const TCHAR* OpName(EMcpIrOp Op)
{
	return OpNames[static_cast<int32>(Op)];
}

TSharedPtr<FJsonObject> ToJson(const FMcpIrDocument& Document)
{
	TArray<TSharedPtr<FJsonValue>> Graphs;
	for (const FMcpIrGraph& Graph : Document.Graphs)
	{
		TArray<TSharedPtr<FJsonValue>> Nodes, Edges;
		for (const FMcpIrNode& Node : Graph.Nodes)
		{
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("id"), Node.Id);
			Row->SetStringField(TEXT("kind"), Node.Kind);
			Row->SetStringField(TEXT("title"), Node.Title);
			Row->SetArrayField(TEXT("position"), Position(Node.Position));
			TArray<TSharedPtr<FJsonValue>> Pins;
			for (const FMcpIrPin& Pin : Node.Pins)
			{
				TSharedPtr<FJsonObject> PinRow = MakeShared<FJsonObject>();
				PinRow->SetStringField(TEXT("name"), Pin.Name);
				PinRow->SetStringField(TEXT("dir"), Pin.bOutput ? TEXT("out") : TEXT("in"));
				PinRow->SetStringField(TEXT("type"), Pin.Type);
				if (!Pin.bOutput && !Pin.Default.IsEmpty())
				{
					PinRow->SetStringField(TEXT("default"), Pin.Default);
				}
				Pins.Add(MakeShared<FJsonValueObject>(PinRow));
			}
			Row->SetArrayField(TEXT("pins"), Pins);
			if (Node.Props.Num() > 0)
			{
				TSharedPtr<FJsonObject> Props = MakeShared<FJsonObject>();
				for (const TPair<FString, FString>& Prop : Node.Props)
				{
					Props->SetStringField(Prop.Key, Prop.Value);
				}
				Row->SetObjectField(TEXT("props"), Props);
			}
			Nodes.Add(MakeShared<FJsonValueObject>(Row));
		}
		for (const FMcpIrEdge& Edge : Graph.Edges)
		{
			TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("fromNode"), Edge.FromNode);
			Row->SetStringField(TEXT("fromPin"), Edge.FromPin);
			Row->SetStringField(TEXT("toNode"), Edge.ToNode);
			Row->SetStringField(TEXT("toPin"), Edge.ToPin);
			Edges.Add(MakeShared<FJsonValueObject>(Row));
		}
		TSharedPtr<FJsonObject> GraphRow = MakeShared<FJsonObject>();
		GraphRow->SetStringField(TEXT("name"), Graph.Name);
		GraphRow->SetArrayField(TEXT("nodes"), Nodes);
		GraphRow->SetArrayField(TEXT("edges"), Edges);
		Graphs.Add(MakeShared<FJsonValueObject>(GraphRow));
	}
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("asset"), Document.Asset);
	Out->SetStringField(TEXT("family"), Document.Family);
	Out->SetArrayField(TEXT("graphs"), Graphs);
	return Out;
}

bool FromJson(const TSharedPtr<FJsonObject>& Json, FMcpIrDocument& Out, FString& OutError)
{
	const TArray<TSharedPtr<FJsonValue>>* Graphs = nullptr;
	if (!Json.IsValid() || !Json->TryGetArrayField(TEXT("graphs"), Graphs) || !Graphs)
	{
		OutError = TEXT("an IR document has a graphs array");
		return false;
	}
	Out.Asset = Str(Json, TEXT("asset"));
	Out.Family = Str(Json, TEXT("family"));
	for (const TSharedPtr<FJsonValue>& GraphValue : *Graphs)
	{
		const TSharedPtr<FJsonObject>* GraphJson = nullptr;
		if (!GraphValue->TryGetObject(GraphJson))
		{
			OutError = TEXT("each graph is an object");
			return false;
		}
		FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
		Graph.Name = Str(*GraphJson, TEXT("name"));
		const TArray<TSharedPtr<FJsonValue>>* Nodes = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Edges = nullptr;
		(*GraphJson)->TryGetArrayField(TEXT("nodes"), Nodes);
		(*GraphJson)->TryGetArrayField(TEXT("edges"), Edges);
		for (const TSharedPtr<FJsonValue>& NodeValue : Nodes ? *Nodes : TArray<TSharedPtr<FJsonValue>>())
		{
			const TSharedPtr<FJsonObject> NodeJson = NodeValue->AsObject();
			if (!NodeJson.IsValid() || Str(NodeJson, TEXT("id")).IsEmpty())
			{
				OutError = FString::Printf(TEXT("a node of graph %s has no id"), *Graph.Name);
				return false;
			}
			FMcpIrNode& Node = Graph.Nodes.AddDefaulted_GetRef();
			Node.Id = Str(NodeJson, TEXT("id"));
			Node.Kind = Str(NodeJson, TEXT("kind"));
			Node.Title = Str(NodeJson, TEXT("title"));
			Node.Position = ReadPosition(NodeJson);
			const TArray<TSharedPtr<FJsonValue>>* Pins = nullptr;
			NodeJson->TryGetArrayField(TEXT("pins"), Pins);
			for (const TSharedPtr<FJsonValue>& PinValue : Pins ? *Pins : TArray<TSharedPtr<FJsonValue>>())
			{
				const TSharedPtr<FJsonObject> PinJson = PinValue->AsObject();
				if (PinJson.IsValid())
				{
					Node.Pins.Add({Str(PinJson, TEXT("name")), Str(PinJson, TEXT("dir")) == TEXT("out"), Str(PinJson, TEXT("type")), Str(PinJson, TEXT("default"))});
				}
			}
			const TSharedPtr<FJsonObject>* Props = nullptr;
			if (NodeJson->TryGetObjectField(TEXT("props"), Props))
			{
				for (const auto& Prop : (*Props)->Values)
				{
					Node.Props.Add(McpJsonKey(Prop.Key), Prop.Value->AsString());
				}
			}
		}
		for (const TSharedPtr<FJsonValue>& EdgeValue : Edges ? *Edges : TArray<TSharedPtr<FJsonValue>>())
		{
			const TSharedPtr<FJsonObject> EdgeJson = EdgeValue->AsObject();
			if (EdgeJson.IsValid())
			{
				Graph.Edges.Add({Str(EdgeJson, TEXT("fromNode")), Str(EdgeJson, TEXT("fromPin")), Str(EdgeJson, TEXT("toNode")), Str(EdgeJson, TEXT("toPin"))});
			}
		}
	}
	return true;
}

TSharedPtr<FJsonObject> OpToJson(const FMcpIrOp& Op)
{
	TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("op"), OpName(Op.Op));
	Json->SetStringField(TEXT("graph"), Op.Graph);
	Json->SetStringField(TEXT("node"), Op.Node);
	auto Maybe = [&](const TCHAR* Field, const FString& Value)
	{
		if (!Value.IsEmpty())
		{
			Json->SetStringField(Field, Value);
		}
	};
	Maybe(TEXT("pin"), Op.Pin);
	Maybe(TEXT("toNode"), Op.ToNode);
	Maybe(TEXT("toPin"), Op.ToPin);
	Maybe(TEXT("kind"), Op.Kind);
	Maybe(TEXT("value"), Op.Value);
	if (Op.Op == EMcpIrOp::AddNode || Op.Op == EMcpIrOp::MoveNode)
	{
		Json->SetArrayField(TEXT("position"), Position(Op.Position));
	}
	return Json;
}

bool OpFromJson(const TSharedPtr<FJsonObject>& Json, FMcpIrOp& Out, FString& OutError)
{
	const FString Name = Json.IsValid() ? Str(Json, TEXT("op")) : FString();
	int32 Index = INDEX_NONE;
	for (int32 Each = 0; Each < UE_ARRAY_COUNT(OpNames); ++Each)
	{
		Index = Name == OpNames[Each] ? Each : Index;
	}
	if (Index == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("unknown op '%s': add_node, remove_node, connect, disconnect, set_default, set_prop or move_node"), *Name);
		return false;
	}
	Out.Op = static_cast<EMcpIrOp>(Index);
	Out.Graph = Str(Json, TEXT("graph"));
	Out.Node = Str(Json, TEXT("node"));
	Out.Pin = Str(Json, TEXT("pin"));
	Out.ToNode = Str(Json, TEXT("toNode"));
	Out.ToPin = Str(Json, TEXT("toPin"));
	Out.Kind = Str(Json, TEXT("kind"));
	Out.Value = Str(Json, TEXT("value"));
	Out.Position = ReadPosition(Json);
	const bool bPinOp = Out.Op == EMcpIrOp::SetDefault || Out.Op == EMcpIrOp::SetProp;
	const bool bEdgeOp = Out.Op == EMcpIrOp::Connect || Out.Op == EMcpIrOp::Disconnect;
	// An edge's pins may be empty: export names a material expression's unnamed output and single unnamed input "", the
	// documented example connects from pin "", and a target's diff hands such edges back as ops. A material reads ""
	// as the node's first output or input; a family whose pins all have names refuses the pin it cannot find.
	if (Out.Node.IsEmpty() || (bPinOp && Out.Pin.IsEmpty()) || (bEdgeOp && Out.ToNode.IsEmpty()) ||
		(Out.Op == EMcpIrOp::AddNode && Out.Kind.IsEmpty() && Out.Value.IsEmpty()))
	{
		OutError = FString::Printf(TEXT("%s needs node%s"), *Name,
			bEdgeOp ? TEXT(" and toNode") : bPinOp ? TEXT(" and pin") : Out.Op == EMcpIrOp::AddNode ? TEXT(" and kind or value") : TEXT(""));
		return false;
	}
	return true;
}
} // namespace McpGraphIr
