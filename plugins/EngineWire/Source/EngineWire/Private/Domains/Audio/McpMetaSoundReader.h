// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "MetasoundFrontendDocument.h"

// A MetaSound document read back as nodes by class, literals by input name, and edges by the input they feed, for the
// audits that check a written graph against what it should be.
struct FMcpMetaSoundReader
{
    const FMetasoundFrontendDocument& Doc;
    const FMetasoundFrontendGraph& Graph;
    TMap<FGuid, const FMetasoundFrontendNode*> Nodes;
    TMap<FGuid, FMetasoundFrontendClassName> Classes;

    explicit FMcpMetaSoundReader(const FMetasoundFrontendDocument& InDoc) : Doc(InDoc), Graph(InDoc.RootGraph.GetConstDefaultGraph())
    {
        for (const FMetasoundFrontendNode& Node : Graph.Nodes)
        {
            Nodes.Add(Node.GetID(), &Node);
            if (const FMetasoundFrontendClass* Class = Doc.Dependencies.FindByPredicate([&](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; }))
            {
                Classes.Add(Node.GetID(), Class->Metadata.GetClassName());
            }
        }
    }

    bool Is(const FGuid& Node, const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant) const
    {
        const FMetasoundFrontendClassName* Class = Classes.Find(Node);
        return Class && Class->Namespace == FName(Namespace) && Class->Name == FName(Name) && Class->Variant == FName(Variant);
    }

    TArray<FGuid> All(const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant) const
    {
        TArray<FGuid> Out;
        for (const FMetasoundFrontendNode& Node : Graph.Nodes)
        {
            if (Is(Node.GetID(), Namespace, Name, Variant))
            {
                Out.Add(Node.GetID());
            }
        }
        return Out;
    }

    const FMetasoundFrontendLiteral* Literal(const FGuid& Node, const TCHAR* Input) const
    {
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        if (!Found)
        {
            return nullptr;
        }
        const FMetasoundFrontendVertex* Vertex = (*Found)->Interface.Inputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == FName(Input); });
        if (!Vertex)
        {
            return nullptr;
        }
        const FMetasoundFrontendVertexLiteral* Value = (*Found)->InputLiterals.FindByPredicate([&](const FMetasoundFrontendVertexLiteral& Each) { return Each.VertexID == Vertex->VertexID; });
        return Value ? &Value->Value : nullptr;
    }

    double Float(const FGuid& Node, const TCHAR* Input, double Fallback) const
    {
        float Value = 0.f;
        const FMetasoundFrontendLiteral* L = Literal(Node, Input);
        return L && L->TryGet(Value) ? double(Value) : Fallback;
    }

    // The node and output that feed an input (none: an invalid guid).
    TPair<FGuid, FName> Into(const FGuid& Node, const TCHAR* Input) const
    {
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        const FMetasoundFrontendVertex* Vertex = Found ? (*Found)->Interface.Inputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == FName(Input); }) : nullptr;
        if (!Vertex)
        {
            return TPair<FGuid, FName>(FGuid(), NAME_None);
        }
        for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
        {
            if (Edge.ToNodeID == Node && Edge.ToVertexID == Vertex->VertexID)
            {
                const FMetasoundFrontendNode* const* From = Nodes.Find(Edge.FromNodeID);
                const FMetasoundFrontendVertex* Out = From ? (*From)->Interface.Outputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.VertexID == Edge.FromVertexID; }) : nullptr;
                return TPair<FGuid, FName>(Edge.FromNodeID, Out ? Out->Name : NAME_None);
            }
        }
        return TPair<FGuid, FName>(FGuid(), NAME_None);
    }

    // Nodes an output feeds, through any input.
    TArray<FGuid> From(const FGuid& Node, FName Output) const
    {
        TArray<FGuid> Out;
        const FMetasoundFrontendNode* const* Found = Nodes.Find(Node);
        const FMetasoundFrontendVertex* Vertex = Found ? (*Found)->Interface.Outputs.FindByPredicate([&](const FMetasoundFrontendVertex& Each) { return Each.Name == Output; }) : nullptr;
        for (const FMetasoundFrontendEdge& Edge : Graph.Edges)
        {
            if (Vertex && Edge.FromNodeID == Node && Edge.FromVertexID == Vertex->VertexID)
            {
                Out.AddUnique(Edge.ToNodeID);
            }
        }
        return Out;
    }

    // Whether an audio output reaches Target through Add nodes only.
    bool Reaches(const FGuid& Start, FName Output, const FGuid& Target) const
    {
        TArray<FGuid> Queue = From(Start, Output);
        TSet<FGuid> Seen;
        for (int32 Head = 0; Head < Queue.Num(); ++Head)
        {
            const FGuid Node = Queue[Head];
            if (Node == Target)
            {
                return true;
            }
            if (Seen.Contains(Node) || !Is(Node, TEXT("UE"), TEXT("Add"), TEXT("Audio")))
            {
                continue;
            }
            Seen.Add(Node);
            Queue.Append(From(Node, TEXT("Out")));
        }
        return false;
    }
};
#endif
