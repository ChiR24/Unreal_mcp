// Copyright (c) 2025 EngineWire Contributors
//
// audit_project's rules (McpAssetAudit.h): each built-in audit as Datalog over the exported facts, and the findings
// read back out of the model.

#include "Domains/AssetWorkflow/Audit/McpAssetAudit.h"

#include "McpAsp.h"

namespace McpAssetAudit
{
namespace
{
// Stratified rules with no choice: clingo's grounder computes their one model, the least model a Datalog engine gives.
// Facts: asset(P) for packages in scope (what is reported), exists(P) for every package the registry knows, script(P) for native ones,
// dep(A,B) and soft(A,B) for hard and soft references, map(P), config(P) (a project config file names it),
// redirector(P), cls(P,C), parent(P,C), changed(P); with the level, actor(L,C), tag(L,T) and uses(L,P). For a caller
// held to paths, no fact names another team's package: dep, soft and uses leave out references to one, so broken never
// says whether one is there, cls and parent leave out a class there, and actor gives the nearest class it may be told of.
const TCHAR* const Broken = TEXT(R"ASP(
broken(A,B) :- asset(A), dep(A,B), not exists(B), not script(B).
broken_soft(A,B) :- asset(A), soft(A,B), not exists(B), not script(B).
#show broken/2. #show broken_soft/2.
)ASP");

// Only assets with both a reference and a referrer can be on a cycle, so the closure is built over those alone.
const TCHAR* const Cycles = TEXT(R"ASP(
mid(A) :- dep(A,_), dep(_,A).
reaches(A,B) :- dep(A,B), mid(A), mid(B).
reaches(A,C) :- reaches(A,B), dep(B,C), mid(C).
in_cycle(A) :- reaches(A,A), asset(A).
cycle(A,B) :- reaches(A,B), reaches(B,A), in_cycle(A).
#show cycle/2.
)ASP");

// Used: what a map, a config file or (with the level) an actor of the open level needs, through hard and soft
// references (a soft reference is cooked too).
const TCHAR* const Unused = TEXT(R"ASP(
used(A) :- map(A). used(A) :- config(A). used(A) :- uses(_,A).
used(B) :- used(A), dep(A,B). used(B) :- used(A), soft(A,B).
unused(A) :- asset(A), not used(A), not redirector(A).
#show unused/1.
)ASP");

// Demand-driven from the changed packages alone (the magic-set form): what refers to them, transitively, and the
// open level's actors that use any of it.
const TCHAR* const Blast = TEXT(R"ASP(
blast(X,A) :- changed(X), dep(A,X). blast(X,A) :- changed(X), soft(A,X).
blast(X,A) :- blast(X,B), dep(A,B). blast(X,A) :- blast(X,B), soft(A,B).
blast_actor(X,L) :- changed(X), uses(L,X). blast_actor(X,L) :- blast(X,B), uses(L,B).
#show blast/2. #show blast_actor/2.
)ASP");

// Chunks: loading a package needs everything it reaches by hard references; a package so reached that ships
// in none of the referrer's chunks, and not in the base chunk 0 every install has, is missing when only the
// referrer's chunk is installed. chunk_needs names the chunk pairs that leaves dependent.
const TCHAR* const Chunks = TEXT(R"ASP(
needs(A,B) :- chunk(A,_), dep(A,B).
needs(A,C) :- needs(A,B), dep(B,C).
together(A,B) :- needs(A,B), chunk(A,X), chunk(B,X).
cross_chunk(A,B) :- needs(A,B), asset(A), chunk(B,_), not together(A,B), not chunk(B,"0").
chunk_needs(X,Y) :- cross_chunk(A,B), chunk(A,X), chunk(B,Y).
#show cross_chunk/2. #show chunk_needs/2.
)ASP");

using FRows = TArray<TSharedPtr<FJsonValue>>;

// A list cut at Max, with its full count.
void Put(const TSharedPtr<FJsonObject>& Out, const TCHAR* Field, const FRows& Rows, int32 Max)
{
    FRows Kept(Rows.GetData(), FMath::Min(Rows.Num(), Max));
    Out->SetArrayField(Field, Kept);
    Out->SetNumberField(FString(Field) + TEXT("Count"), Rows.Num());
}

TSharedPtr<FJsonValue> Pair(const TCHAR* A, const FString& ValueA, const TCHAR* B, const FString& ValueB)
{
    TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetStringField(A, ValueA);
    Row->SetStringField(B, ValueB);
    return MakeShared<FJsonValueObject>(Row);
}

FString Find(TMap<FString, FString>& Parent, const FString& At)
{
    FString Root = At;
    while (Parent.FindRef(Root) != Root) Root = Parent.FindRef(Root);
    return Parent.Add(At, Root);
}
} // namespace

const TArray<FString>& AuditNames()
{
    static const TArray<FString> Names = {TEXT("broken"), TEXT("cycles"), TEXT("unused"), TEXT("blast"), TEXT("chunks")};
    return Names;
}

FString Rules(const TArray<FString>& Audits)
{
    FString Out;
    for (const FString& Audit : Audits)
    {
        Out += Audit == TEXT("broken") ? Broken : Audit == TEXT("cycles") ? Cycles : Audit == TEXT("unused") ? Unused
             : Audit == TEXT("blast") ? Blast : Audit == TEXT("chunks") ? Chunks : TEXT("");
    }
    return Out;
}

FString Guard(const FString& Rules)
{
    for (const TCHAR* Directive : {TEXT("#include"), TEXT("#script")})
    {
        if (Rules.Contains(Directive, ESearchCase::CaseSensitive))
        {
            return FString::Printf(TEXT("rules may not use %s: an audit reads only the project's facts."), Directive);
        }
    }
    return FString();
}

TSharedPtr<FJsonObject> Findings(const TArray<McpAsp::FAtom>& Model, int32 Max)
{
    FRows BrokenRows, UnusedRows, CustomRows, CrossRows, NeedRows;
    TMap<FString, FRows> BlastAssets, BlastActors;
    TMap<FString, FString> Parent; // the cycles: union-find over cycle(A,B)
    for (const McpAsp::FAtom& Atom : Model)
    {
        TArray<FString> Args;
        for (const FString& Arg : Atom.Args) Args.Add(McpAsp::Unquote(Arg));
        const bool bTwo = Args.Num() == 2;
        if ((Atom.Name == TEXT("broken") || Atom.Name == TEXT("broken_soft")) && bTwo)
        {
            TSharedPtr<FJsonValue> Row = Pair(TEXT("asset"), Args[0], TEXT("missing"), Args[1]);
            Row->AsObject()->SetBoolField(TEXT("soft"), Atom.Name == TEXT("broken_soft"));
            BrokenRows.Add(Row);
        }
        else if (Atom.Name == TEXT("cross_chunk") && bTwo) CrossRows.Add(Pair(TEXT("asset"), Args[0], TEXT("needs"), Args[1]));
        else if (Atom.Name == TEXT("chunk_needs") && bTwo) NeedRows.Add(Pair(TEXT("chunk"), Args[0], TEXT("needsChunk"), Args[1]));
        else if (Atom.Name == TEXT("unused") && Args.Num() == 1) UnusedRows.Add(MakeShared<FJsonValueString>(Args[0]));
        else if (Atom.Name == TEXT("blast") && bTwo) BlastAssets.FindOrAdd(Args[0]).Add(MakeShared<FJsonValueString>(Args[1]));
        else if (Atom.Name == TEXT("blast_actor") && bTwo) BlastActors.FindOrAdd(Args[0]).Add(MakeShared<FJsonValueString>(Args[1]));
        else if (Atom.Name == TEXT("cycle") && bTwo)
        {
            Parent.FindOrAdd(Args[0], Args[0]);
            Parent.FindOrAdd(Args[1], Args[1]);
            Parent.Add(Find(Parent, Args[0]), Find(Parent, Args[1]));
        }
        else
        {
            TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("atom"), Atom.Text);
            Row->SetStringField(TEXT("name"), Atom.Name);
            FRows ArgRows;
            for (const FString& Arg : Args) ArgRows.Add(MakeShared<FJsonValueString>(Arg));
            Row->SetArrayField(TEXT("args"), ArgRows);
            CustomRows.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Put(Out, TEXT("broken"), BrokenRows, Max);
    Put(Out, TEXT("unused"), UnusedRows, Max);
    TMap<FString, TArray<FString>> Groups;
    TArray<FString> Members;
    Parent.GetKeys(Members);
    Members.Sort();
    for (const FString& Member : Members) Groups.FindOrAdd(Find(Parent, Member)).Add(Member);
    FRows CycleRows;
    for (const TPair<FString, TArray<FString>>& Group : Groups)
    {
        FRows Assets;
        for (const FString& Member : Group.Value) Assets.Add(MakeShared<FJsonValueString>(Member));
        CycleRows.Add(MakeShared<FJsonValueArray>(Assets));
    }
    Put(Out, TEXT("cycles"), CycleRows, Max);
    TSet<FString> Changed;
    for (const TPair<FString, FRows>& Each : BlastAssets) Changed.Add(Each.Key);
    for (const TPair<FString, FRows>& Each : BlastActors) Changed.Add(Each.Key);
    FRows BlastRows;
    for (const FString& Name : Changed)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("changed"), Name);
        Put(Row, TEXT("assets"), BlastAssets.FindRef(Name), Max);
        Put(Row, TEXT("actors"), BlastActors.FindRef(Name), Max);
        BlastRows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Put(Out, TEXT("blast"), BlastRows, Max);
    Put(Out, TEXT("crossChunk"), CrossRows, Max);
    Put(Out, TEXT("chunkNeeds"), NeedRows, Max);
    Put(Out, TEXT("custom"), CustomRows, Max);
    return Out;
}
} // namespace McpAssetAudit
