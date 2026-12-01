// Copyright (c) 2025 EngineWire Contributors

// The graph IR over a MetaSound (source or patch): one graph, its default page. A node's id is its node id; its kind is
// its class name and major version (UE.Sine.Audio:1); an input's default is its literal as JSON text (0.5, true, "a",
// [1,2], an asset path in quotes). Graph inputs and outputs are the MetaSound's interface, so they are read here but
// added and removed with the interface tools, not as nodes. Edits go through the document builder the engine holds for
// the asset, as the MetaSound editor makes them.

#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Dom/JsonValue.h"
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"
#include "Serialization/JsonReader.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"

namespace McpGraphIrMetaSoundDetail
{
FString LiteralText(const FMetasoundFrontendLiteral& Literal)
{
	TSharedPtr<FJsonValue> Value;
	bool bBool = false; int32 Int = 0; float Float = 0.f; FString String; UObject* Object = nullptr;
	TArray<bool> Bools; TArray<int32> Ints; TArray<float> Floats; TArray<FString> Strings; TArray<UObject*> Objects;
	auto Array = [](auto& Items, auto Make) { TArray<TSharedPtr<FJsonValue>> Out; for (const auto& Item : Items) { Out.Add(Make(Item)); } return MakeShared<FJsonValueArray>(Out); };
	auto ObjectValue = [](UObject* Item) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueString>(Item ? Item->GetPathName() : FString()); };
	if (Literal.TryGet(bBool)) { Value = MakeShared<FJsonValueBoolean>(bBool); }
	else if (Literal.TryGet(Int)) { Value = MakeShared<FJsonValueNumber>(Int); }
	else if (Literal.TryGet(Float)) { Value = MakeShared<FJsonValueNumber>(Float); }
	else if (Literal.TryGet(String)) { Value = MakeShared<FJsonValueString>(String); }
	else if (Literal.TryGet(Object)) { Value = ObjectValue(Object); }
	else if (Literal.TryGet(Bools)) { Value = Array(Bools, [](bool B) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueBoolean>(B); }); }
	else if (Literal.TryGet(Ints)) { Value = Array(Ints, [](int32 I) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueNumber>(I); }); }
	else if (Literal.TryGet(Floats)) { Value = Array(Floats, [](float F) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueNumber>(F); }); }
	else if (Literal.TryGet(Strings)) { Value = Array(Strings, [](const FString& S) -> TSharedPtr<FJsonValue> { return MakeShared<FJsonValueString>(S); }); }
	else if (Literal.TryGet(Objects)) { Value = Array(Objects, ObjectValue); }
	if (!Value.IsValid())
	{
		return FString();
	}
	// JSON text (a string keeps its quotes), so SetDefault reads it back as the same value.
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(TArray<TSharedPtr<FJsonValue>>{Value}, Writer);
	return Text.Mid(1, Text.Len() - 2);
}

FString Id(const FGuid& Guid)
{
	return Guid.ToString(EGuidFormats::Digits);
}
} // namespace McpGraphIrMetaSoundDetail

bool FMcpMetaSoundIrAdapter::CanRead(const UObject& Asset) const
{
	return Asset.GetClass()->ImplementsInterface(UMetaSoundDocumentInterface::StaticClass());
}

bool FMcpMetaSoundIrAdapter::Export(UObject& Asset, FMcpIrDocument& Out, FString& OutError) const
{
	TScriptInterface<IMetaSoundDocumentInterface> Document(&Asset);
	const FMetasoundFrontendDocument& Doc = Document->GetConstDocument();
	const FMetasoundFrontendGraph& Page = Doc.RootGraph.GetConstDefaultGraph();
	Out.Asset = Asset.GetPathName();
	Out.Family = Family();
	FMcpIrGraph& Graph = Out.Graphs.AddDefaulted_GetRef();
	Graph.Name = TEXT("Graph");
	TMap<TPair<FGuid, FGuid>, FString> Names;
	for (const FMetasoundFrontendNode& Node : Page.Nodes)
	{
		const FMetasoundFrontendClass* Class = Doc.Dependencies.FindByPredicate([&](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; });
		FMcpIrNode& Row = Graph.Nodes.AddDefaulted_GetRef();
		Row.Id = McpGraphIrMetaSoundDetail::Id(Node.GetID());
		Row.Kind = Class ? FString::Printf(TEXT("%s:%d"), *Class->Metadata.GetClassName().ToString(), Class->Metadata.GetVersion().Major) : FString();
		Row.Title = Node.Name.ToString();
		// A node can sit in several views; the first view's place stands for it.
		if (const auto First = Node.Style.Display.Locations.CreateConstIterator())
		{
			Row.Position = First->Value;
		}
		for (const FMetasoundFrontendVertex& Input : Node.Interface.Inputs)
		{
			const FMetasoundFrontendVertexLiteral* Literal = Node.InputLiterals.FindByPredicate([&](const FMetasoundFrontendVertexLiteral& Each) { return Each.VertexID == Input.VertexID; });
			Row.Pins.Add({Input.Name.ToString(), false, Input.TypeName.ToString(), Literal ? McpGraphIrMetaSoundDetail::LiteralText(Literal->Value) : FString()});
			Names.Add({Node.GetID(), Input.VertexID}, Input.Name.ToString());
		}
		for (const FMetasoundFrontendVertex& Output : Node.Interface.Outputs)
		{
			Row.Pins.Add({Output.Name.ToString(), true, Output.TypeName.ToString(), FString()});
			Names.Add({Node.GetID(), Output.VertexID}, Output.Name.ToString());
		}
	}
	for (const FMetasoundFrontendEdge& Edge : Page.Edges)
	{
		const FString* From = Names.Find({Edge.FromNodeID, Edge.FromVertexID});
		const FString* To = Names.Find({Edge.ToNodeID, Edge.ToVertexID});
		if (From && To)
		{
			Graph.Edges.Add({McpGraphIrMetaSoundDetail::Id(Edge.FromNodeID), *From, McpGraphIrMetaSoundDetail::Id(Edge.ToNodeID), *To});
		}
	}
	return true;
}

bool FMcpMetaSoundIrAdapter::Apply(UObject& Asset, const TArray<FMcpIrOp>& Ops, FMcpIrApplyResult& Out) const
{
	TScriptInterface<IMetaSoundDocumentInterface> Document(&Asset);
	MCP_METASOUND_BUILDER(Builder, Document);
	Asset.Modify();
	for (int32 Index = 0; Index < Ops.Num() && Out.FailedOp < 0; ++Index)
	{
		const FMcpIrOp& Op = Ops[Index];
		FGuid Node, To;
		FGuid::Parse(Out.Resolve(Op.Node), Node);
		FGuid::Parse(Out.Resolve(Op.ToNode), To);
		bool bDone = false;
		if (Op.Op == EMcpIrOp::AddNode)
		{
			FString Name, Major;
			FMetasoundFrontendClassName ClassName;
			if (!Op.Kind.Split(TEXT(":"), &Name, &Major, ESearchCase::IgnoreCase, ESearchDir::FromEnd) || !FMetasoundFrontendClassName::Parse(Name, ClassName))
			{
				Out.Error = FString::Printf(TEXT("'%s' is not Namespace.Name.Variant:MajorVersion"), *Op.Kind);
			}
			else if (const FMetasoundFrontendNode* Made = Builder.AddNodeByClassName(ClassName, FCString::Atoi(*Major)))
			{
				Out.Added.Add(Op.Node, McpGraphIrMetaSoundDetail::Id(Made->GetID()));
				Builder.SetNodeLocation(Made->GetID(), Op.Position);
				bDone = true;
			}
			else
			{
				Out.Error = FString::Printf(TEXT("no MetaSound node class %s (version %s) is registered"), *Name, *Major);
			}
		}
		else if (!Builder.FindNode(Node))
		{
			Out.Error = FString::Printf(TEXT("no node %s"), *Op.Node);
		}
		else if (Op.Op == EMcpIrOp::RemoveNode)
		{
			bDone = Builder.RemoveNode(Node);
		}
		else if (Op.Op == EMcpIrOp::MoveNode)
		{
			bDone = Builder.SetNodeLocation(Node, Op.Position);
		}
		else if (Op.Op == EMcpIrOp::SetDefault)
		{
			const FMetasoundFrontendVertex* Input = Builder.FindNodeInput(Node, FName(*Op.Pin));
			TArray<TSharedPtr<FJsonValue>> Parsed;
			FMetasoundFrontendLiteral Literal;
			TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
			if (!Input)
			{
				Out.Error = FString::Printf(TEXT("%s has no input %s"), *Op.Node, *Op.Pin);
			}
			else if (Op.Value.IsEmpty())
			{
				bDone = Builder.RemoveNodeInputDefault(Node, Input->VertexID);
			}
			else if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("[") + Op.Value + TEXT("]")), Parsed) || Parsed.Num() != 1)
			{
				Out.Error = FString::Printf(TEXT("'%s' is not a JSON value"), *Op.Value);
			}
			else
			{
				Params->SetField(TEXT("defaultValue"), Parsed[0]);
				bDone = McpAudioAuthoring::MetaSoundLiteralFromParams(Params, Input->TypeName.ToString(), Literal, Out.Error) &&
					Builder.SetNodeInputDefault(Node, Input->VertexID, Literal);
			}
		}
		else if (Op.Op == EMcpIrOp::Connect || Op.Op == EMcpIrOp::Disconnect)
		{
			const FMetasoundFrontendVertex* From = Builder.FindNodeOutput(Node, FName(*Op.Pin));
			const FMetasoundFrontendVertex* Into = Builder.FindNodeInput(To, FName(*Op.ToPin));
			FMetasoundFrontendEdge Edge;
			Edge.FromNodeID = Node;
			Edge.ToNodeID = To;
			Edge.FromVertexID = From ? From->VertexID : FGuid();
			Edge.ToVertexID = Into ? Into->VertexID : FGuid();
			if (!From || !Into)
			{
				Out.Error = FString::Printf(TEXT("no pin %s.%s or %s.%s"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
			}
			else if (Op.Op == EMcpIrOp::Disconnect)
			{
				bDone = Builder.RemoveEdge(Edge);
			}
			else if (Builder.CanAddEdge(Edge))
			{
				Builder.AddEdge(MoveTemp(Edge));
				bDone = true;
			}
			else
			{
				Out.Error = FString::Printf(TEXT("%s.%s cannot feed %s.%s (types differ, or the input is wired)"), *Op.Node, *Op.Pin, *Op.ToNode, *Op.ToPin);
			}
		}
		else
		{
			Out.Error = TEXT("a MetaSound node has no props: its settings are input defaults");
		}
		if (!bDone)
		{
			Out.FailedOp = Index;
			Out.Error = Out.Error.IsEmpty() ? FString::Printf(TEXT("%s on %s did not apply"), McpGraphIr::OpName(Op.Op), *Op.Node) : Out.Error;
			break;
		}
		++Out.Applied;
	}
	MCP_METASOUND_FINISH(Builder);
	Asset.MarkPackageDirty();
	return Out.FailedOp < 0;
}
#endif
