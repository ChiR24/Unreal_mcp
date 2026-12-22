// Copyright (c) 2025 EngineWire Contributors

#include "TexGraph/McpTexGraph.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace McpTexGraph
{
namespace
{
/** An id, a type or an output name: letters, digits and _, 1 to 64 characters. A type names an expression class and an
 *  output name is part of its texture's asset name, so neither needs more. */
bool TgIsWord(const FString& S)
{
	if (S.IsEmpty() || S.Len() > 64) return false;
	for (const TCHAR C : S)
		if (!FChar::IsAlnum(C) && C != TEXT('_')) return false;
	return true;
}

/** A pin name: within the 1023 characters an engine name holds (a pin is found by a name made from it), with no control
 *  characters. A pin's own name can hold spaces (a subgraph's parameters), so no narrower set is asked of it. */
bool TgIsPinName(const FString& S)
{
	if (S.IsEmpty() || S.Len() >= NAME_SIZE) return false;
	for (const TCHAR C : S)
		if (C < TEXT(' ')) return false;
	return true;
}
} // namespace

bool ValueText(const TSharedPtr<FJsonValue>& Value, FString& Out)
{
	const TSharedPtr<FJsonObject>* O = nullptr;
	if (!Value.IsValid()) return false;
	if (Value->Type == EJson::Number) Out = FString::SanitizeFloat(Value->AsNumber());
	else if (Value->Type == EJson::Boolean) Out = Value->AsBool() ? TEXT("true") : TEXT("false");
	else if (Value->Type == EJson::String) Out = Value->AsString();
	else if (Value->TryGetObject(O) && O)
	{
		auto N = [&](const TCHAR* F, double D) { double V = D; (*O)->TryGetNumberField(F, V); return FString::SanitizeFloat(V); };
		if ((*O)->HasField(TEXT("r"))) Out = FString::Printf(TEXT("(R=%s,G=%s,B=%s,A=%s)"), *N(TEXT("r"), 0), *N(TEXT("g"), 0), *N(TEXT("b"), 0), *N(TEXT("a"), 1));
		else if ((*O)->HasField(TEXT("x"))) Out = FString::Printf(TEXT("(X=%s,Y=%s,Z=%s,W=%s)"), *N(TEXT("x"), 0), *N(TEXT("y"), 0), *N(TEXT("z"), 0), *N(TEXT("w"), 0));
		else return false;
	}
	else return false;
	return true;
}

bool Parse(const TSharedPtr<FJsonObject>& Payload, TArray<FNodeSpec>& Out, FString& Code, FString& Why)
{
	Code = TEXT("INVALID_ARGUMENT");
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (!Payload->TryGetArrayField(TEXT("nodes"), List) || !List || List->Num() == 0 || List->Num() > 512)
	{
		Why = TEXT("nodes: 1 to 512 nodes {id, type, params, inputs}");
		return false;
	}
	for (int32 I = 0; I < List->Num(); ++I)
	{
		const TSharedPtr<FJsonObject>* O = nullptr;
		FNodeSpec Node;
		if (!(*List)[I]->TryGetObject(O) || !O || !(*O)->TryGetStringField(TEXT("id"), Node.Id) || !(*O)->TryGetStringField(TEXT("type"), Node.Type))
		{
			Why = FString::Printf(TEXT("nodes[%d] needs an id and a type"), I);
			return false;
		}
		// Each name below becomes an engine name (a node class, a pin, a texture), which stops the editor past 1023
		// characters: bounded here, before any is made, with the field named and a long value not echoed back.
		if (!TgIsWord(Node.Id))
		{
			Why = FString::Printf(TEXT("nodes[%d].id '%s': letters, digits and _ only, 1 to 64 characters"), I, *Node.Id.Left(64));
			return false;
		}
		if (!TgIsWord(Node.Type))
		{
			Why = FString::Printf(TEXT("nodes[%d].type: a Texture Graph expression type, letters, digits and _ only, 1 to 64 characters (Noise, Blend, Output...)"), I);
			return false;
		}
		if (!(*O)->TryGetStringField(TEXT("name"), Node.OutputName)) Node.OutputName = Node.Id;
		if (!TgIsWord(Node.OutputName))
		{
			Why = FString::Printf(TEXT("nodes[%d].name: letters, digits and _ only, 1 to 64 characters (it is part of the texture's asset name)"), I);
			return false;
		}
		const TSharedPtr<FJsonObject>* Params = nullptr;
		if ((*O)->TryGetObjectField(TEXT("params"), Params) && Params)
			for (const auto& P : (*Params)->Values)
			{
				const FString Key(*P.Key);
				FString Text;
				if (!TgIsPinName(Key))
				{
					Why = FString::Printf(TEXT("nodes[%d].params: a pin name of 1 to 1023 characters, no control characters"), I);
					return false;
				}
				// Enum names, asset paths and name pins are read into engine names, so a literal holds what a name does.
				if (!ValueText(P.Value, Text) || Text.Len() >= NAME_SIZE)
				{
					Why = FString::Printf(TEXT("nodes[%d].params.%s: a number, boolean, string of at most 1023 characters, {r, g, b, a} or {x, y, z, w}"), I, *Key.Left(64));
					return false;
				}
				Node.Params.Add(Key, Text);
			}
		const TSharedPtr<FJsonObject>* Inputs = nullptr;
		if ((*O)->TryGetObjectField(TEXT("inputs"), Inputs) && Inputs)
			for (const auto& P : (*Inputs)->Values)
			{
				const FString Key(*P.Key);
				FString From;
				FSource Source;
				const bool bText = TgIsPinName(Key) && P.Value.IsValid() && P.Value->TryGetString(From);
				if (bText && !From.Split(TEXT("."), &Source.Node, &Source.Pin)) Source.Node = From;
				if (!bText || !TgIsWord(Source.Node) || (!Source.Pin.IsEmpty() && !TgIsPinName(Source.Pin)))
				{
					Why = FString::Printf(TEXT("nodes[%d].inputs.%s: a pin name of 1 to 1023 characters wired from \"node\" or \"node.Pin\" (node an id, Pin a pin name)"), I, *Key.Left(64));
					return false;
				}
				Node.Inputs.Add(Key, Source);
			}
		const TSharedPtr<FJsonObject>* Settings = nullptr;
		if ((*O)->TryGetObjectField(TEXT("settings"), Settings) && Settings) Node.Settings = *Settings;
		for (const FNodeSpec& Earlier : Out)
			if (Earlier.Id == Node.Id)
			{
				Why = FString::Printf(TEXT("node id '%s' is used twice"), *Node.Id);
				return false;
			}
		Out.Add(MoveTemp(Node));
	}
	return true;
}

bool Compile(const TArray<FNodeSpec>& Nodes, FCompiled& Out, FString& Code, FString& Why)
{
	TMap<FString, int32> Index;
	for (int32 I = 0; I < Nodes.Num(); ++I) Index.Add(Nodes[I].Id, I);
	TArray<TArray<int32>> Users;
	Users.SetNum(Nodes.Num());
	TArray<int32> InDegree;
	InDegree.Init(0, Nodes.Num());
	for (int32 I = 0; I < Nodes.Num(); ++I)
		for (const auto& In : Nodes[I].Inputs)
		{
			const int32* From = Index.Find(In.Value.Node);
			if (!From)
			{
				Code = TEXT("UNKNOWN_NODE");
				Why = FString::Printf(TEXT("%s.%s is wired from '%s', which is no node of the graph"), *Nodes[I].Id, *In.Key, *In.Value.Node);
				return false;
			}
			Users[*From].Add(I);
			++InDegree[I];
			++Out.Edges;
		}
	// Kahn: sources first, then each node once all its inputs are placed.
	TArray<int32> Order, Queue;
	for (int32 I = 0; I < Nodes.Num(); ++I)
		if (InDegree[I] == 0) Queue.Add(I);
	TArray<int32> Left = InDegree;
	for (int32 Q = 0; Q < Queue.Num(); ++Q)
	{
		Order.Add(Queue[Q]);
		for (const int32 U : Users[Queue[Q]])
			if (--Left[U] == 0) Queue.Add(U);
	}
	if (Order.Num() < Nodes.Num())
	{
		// Every node left has an unplaced input: walk back along those until a node repeats, and that loop is the cycle.
		int32 At = INDEX_NONE;
		for (int32 I = 0; I < Nodes.Num() && At == INDEX_NONE; ++I)
			if (Left[I] > 0) At = I;
		TArray<int32> Walk;
		while (!Walk.Contains(At))
		{
			Walk.Add(At);
			for (const auto& In : Nodes[At].Inputs)
			{
				const int32 From = Index[In.Value.Node];
				if (Left[From] > 0)
				{
					At = From;
					break;
				}
			}
		}
		// The walk went against the data: At feeds the last node walked, which feeds the one before, back to At.
		TArray<FString> Loop = {Nodes[At].Id};
		for (int32 I = Walk.Num() - 1; I >= Walk.IndexOfByKey(At); --I) Loop.Add(Nodes[Walk[I]].Id);
		Code = TEXT("GRAPH_CYCLE");
		Why = FString::Printf(TEXT("The graph has a cycle, %s: a texture graph must be acyclic."), *FString::Join(Loop, TEXT(" -> ")));
		return false;
	}
	// Live nodes: what some output depends on.
	TArray<bool> Live;
	Live.Init(false, Nodes.Num());
	TArray<int32> Stack;
	TSet<FString> Names;
	for (int32 I = 0; I < Nodes.Num(); ++I)
	{
		if (!Nodes[I].IsOutput()) continue;
		bool bTaken = false;
		Names.Add(Nodes[I].OutputName, &bTaken);
		if (bTaken)
		{
			Code = TEXT("DUPLICATE_OUTPUT");
			Why = FString::Printf(TEXT("Two outputs are named '%s'."), *Nodes[I].OutputName);
			return false;
		}
		Stack.Add(I);
	}
	if (Stack.Num() == 0)
	{
		Code = TEXT("NO_OUTPUT");
		Why = TEXT("The graph has no Output node, so nothing would be produced.");
		return false;
	}
	while (Stack.Num())
	{
		const int32 I = Stack.Pop();
		if (Live[I]) continue;
		Live[I] = true;
		for (const auto& In : Nodes[I].Inputs) Stack.Add(Index[In.Value.Node]);
	}
	// Hash-consing in order: a node equal to an earlier one in type, parameters and merged inputs is that node.
	TMap<FString, FString> Seen;
	TMap<FString, int32> Wave;
	for (const int32 I : Order)
	{
		if (!Live[I])
		{
			Out.Dead.Add(Nodes[I].Id);
			continue;
		}
		FNodeSpec Node = Nodes[I];
		int32 W = 0;
		for (auto& In : Node.Inputs)
		{
			if (const FString* Kept = Out.Merged.Find(In.Value.Node)) In.Value.Node = *Kept;
			W = FMath::Max(W, Wave[In.Value.Node] + 1);
		}
		TArray<FString> Parts;
		for (const auto& P : Node.Params) Parts.Add(P.Key + TEXT("=") + P.Value);
		for (const auto& In : Node.Inputs) Parts.Add(In.Key + TEXT("<") + In.Value.Node + TEXT(".") + In.Value.Pin);
		Parts.Sort();
		const FString Key = Node.Type + TEXT("|") + FString::Join(Parts, TEXT("|"));
		if (const FString* Same = Node.IsOutput() ? nullptr : Seen.Find(Key))
		{
			Out.Merged.Add(Node.Id, *Same);
			continue;
		}
		Seen.Add(Key, Node.Id);
		Wave.Add(Node.Id, W);
		Out.Waves.Add(W);
		Out.Order.Add(MoveTemp(Node));
	}
	return true;
}
} // namespace McpTexGraph
