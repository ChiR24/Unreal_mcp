// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/AssetWorkflow/GraphIr/McpGraphIrMetaSound.h"

#if MCP_HAS_GRAPH_IR_METASOUND
#include "Domains/AudioAuthoring/McpAudioAuthoringPrivate.h"

// Nodes, defaults and edges added to a MetaSound document through its builder, for the compilers that write whole
// graphs (the modal bank, the adaptive score). A failure names what could not be added and leaves Error set.
struct FMcpMetaSoundWriter
{
    FMetaSoundFrontendDocumentBuilder& Builder;
    FString& Error;

    // A registered class at its highest major version (the Biquad Filter is at 2 where others are at 1).
    FGuid Add(const TCHAR* Namespace, const TCHAR* Name, const TCHAR* Variant, const FVector2D& At)
    {
        const FMetasoundFrontendClassName ClassName{FName(Namespace), FName(Name), FName(Variant)};
        int32 Major = 1;
#if MCP_HAS_METASOUND_SEARCH_ENGINE
        FMetasoundFrontendClass Highest;
        if (Metasound::Frontend::ISearchEngine::Get().FindClassWithHighestVersion(ClassName, Highest))
        {
            Major = Highest.Metadata.GetVersion().Major;
        }
#endif
        const FMetasoundFrontendNode* Node = Builder.AddNodeByClassName(ClassName, Major);
        if (!Node)
        {
            Error = FString::Printf(TEXT("The MetaSound node class %s.%s.%s is not registered."), Namespace, Name, Variant);
            return FGuid();
        }
        Builder.SetNodeLocation(Node->GetID(), At);
        return Node->GetID();
    }

    template <typename T>
    bool Default(const FGuid& Node, const TCHAR* Input, T Value)
    {
        const FMetasoundFrontendVertex* Vertex = Builder.FindNodeInput(Node, FName(Input));
        FMetasoundFrontendLiteral Literal;
        Literal.Set(Value);
        if (!Vertex || !Builder.SetNodeInputDefault(Node, Vertex->VertexID, Literal))
        {
            Error = FString::Printf(TEXT("Could not set %s."), Input);
            return false;
        }
        return true;
    }

    bool Connect(const FGuid& From, FName Output, const FGuid& To, FName Input)
    {
        const FMetasoundFrontendVertex* Out = Builder.FindNodeOutput(From, Output);
        const FMetasoundFrontendVertex* In = Builder.FindNodeInput(To, Input);
        FMetasoundFrontendEdge Edge;
        Edge.FromNodeID = From;
        Edge.ToNodeID = To;
        Edge.FromVertexID = Out ? Out->VertexID : FGuid();
        Edge.ToVertexID = In ? In->VertexID : FGuid();
        if (!Out || !In || !Builder.CanAddEdge(Edge))
        {
            Error = FString::Printf(TEXT("Could not connect %s to %s."), *Output.ToString(), *Input.ToString());
            return false;
        }
        Builder.AddEdge(MoveTemp(Edge));
        return true;
    }

    /** Every node of the default graph but the interface's and graph inputs and outputs, then every edge left (one
     *  input wired straight to an output survives its nodes), so the graph is rebuilt onto free inputs; the kept nodes
     *  keep their defaults. */
    void RemoveAuthoredNodes(const FMetasoundFrontendDocument& Doc)
    {
        TArray<FGuid> Old;
        for (const FMetasoundFrontendNode& Node : Doc.RootGraph.GetConstDefaultGraph().Nodes)
        {
            const FMetasoundFrontendClass* Class = Doc.Dependencies.FindByPredicate([&](const FMetasoundFrontendClass& Each) { return Each.ID == Node.ClassID; });
            const EMetasoundFrontendClassType Type = Class ? Class->Metadata.GetType() : EMetasoundFrontendClassType::External;
            if (Type != EMetasoundFrontendClassType::Input && Type != EMetasoundFrontendClassType::Output)
            {
                Old.Add(Node.GetID());
            }
        }
        for (const FGuid& Id : Old)
        {
            Builder.RemoveNode(Id);
        }
        const TArray<FMetasoundFrontendEdge> Kept = Doc.RootGraph.GetConstDefaultGraph().Edges;
        for (const FMetasoundFrontendEdge& Edge : Kept)
        {
            Builder.RemoveEdge(Edge);
        }
    }
};
#endif
