// Copyright (c) 2025 EngineWire Contributors
//
// audit_metahuman (McpMetaHumanAudit.h): the character as facts, judged by rule set metahuman; the findings rendered.

#include "Domains/MetaHuman/Audit/McpMetaHumanAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpMetaHumanAudit
{
namespace
{
McpDatalog::FFactSet FactsOf(const FCharacter& Character)
{
    McpDatalog::FFactSet Facts;
    const auto N = [](int64 V) { return McpDatalog::FValue::Number(V); };
    const auto S = [](const FString& V) { return McpDatalog::FValue::Symbol(V); };
    for (int32 M = 0; M < Character.Meshes.Num(); ++M)
    {
        const FMesh& Mesh = Character.Meshes[M];
        Facts.Add(TEXT("mesh"), {N(M), N(Mesh.bFace), N(Mesh.bDna), N(Mesh.bPostProcess), N(Mesh.Lods.Num())});
        for (int32 L = 0; L < Mesh.Lods.Num(); ++L)
        {
            const FLod& Lod = Mesh.Lods[L];
            Facts.Add(TEXT("lod"), {N(M), N(L), McpDatalog::FValue::Float(Lod.ScreenSize), N(Lod.Triangles), N(Lod.MaxInfluences), N(Lod.Unweighted)});
        }
    }
    for (int32 G = 0; G < Character.Grooms.Num(); ++G)
    {
        const FGroom& Groom = Character.Grooms[G];
        Facts.Add(TEXT("groom"), {N(G), S(Groom.Groom), N(Groom.bBinding), S(Groom.BindingGroom), S(Groom.BindingTarget), S(Groom.ParentMesh)});
    }
    if (Character.bLodSync)
    {
        Facts.Add(TEXT("lod_sync"), {});
    }
    Facts.Add(TEXT("max_influences"), {N(MaxPlatformInfluences)});
    return Facts;
}

FString MeshDetail(const FMesh& Mesh, const FString& Kind, int32 Lod)
{
    if (Kind == TEXT("face_without_dna"))
    {
        return TEXT("the face has no DNA asset user data: RigLogic has no rig to evaluate, so the face does not move");
    }
    if (Kind == TEXT("face_without_post_process"))
    {
        return TEXT("the face mesh has no post-process Anim Blueprint: the RigLogic node that drives its joints never runs");
    }
    const FLod& Level = Mesh.Lods[Lod];
    if (Kind == TEXT("lod_screen_size_order"))
    {
        return FString::Printf(TEXT("LOD %d switches in at screen size %.3f, not below LOD %d's %.3f: it is never shown, or shown nearer"),
                               Lod, Level.ScreenSize, Lod - 1, Mesh.Lods[Lod - 1].ScreenSize);
    }
    if (Kind == TEXT("lod_triangles_grow"))
    {
        return FString::Printf(TEXT("LOD %d has %d triangles, more than LOD %d's %d"), Lod, Level.Triangles, Lod - 1, Mesh.Lods[Lod - 1].Triangles);
    }
    if (Kind == TEXT("unweighted_vertices"))
    {
        return FString::Printf(TEXT("%d vertices of LOD %d have no skin weight: they stay at the origin of their bone space"), Level.Unweighted, Lod);
    }
    return FString::Printf(TEXT("LOD %d has vertices with %d bone influences; most platforms skin %d, the rest are dropped"),
                           Lod, Level.MaxInfluences, MaxPlatformInfluences);
}

FString GroomDetail(const FGroom& Groom, const FString& Kind)
{
    if (Kind == TEXT("groom_no_asset"))
    {
        return TEXT("the groom component has no groom asset");
    }
    if (Kind == TEXT("groom_unbound"))
    {
        return FString::Printf(TEXT("%s rides %s with no binding asset: the hair follows the root bone, not the skin"), *Groom.Groom, *Groom.ParentMesh);
    }
    if (Kind == TEXT("groom_binding_wrong_groom"))
    {
        return FString::Printf(TEXT("its binding was made for %s, not %s: the binding is skipped"),
                               Groom.BindingGroom.IsEmpty() ? TEXT("no groom") : *Groom.BindingGroom, *Groom.Groom);
    }
    return FString::Printf(TEXT("its binding was made for %s, but it rides %s: the hair roots land off the skin"),
                           Groom.BindingTarget.IsEmpty() ? TEXT("no mesh") : *Groom.BindingTarget, *Groom.ParentMesh);
}
} // namespace

TArray<FIssue> Audit(const FCharacter& Character, FString* OutError)
{
    TArray<FIssue> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("metahuman"), FactsOf(Character), Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("issue")))
    {
        const int32 Section = int32(Row[0].Int);
        const int32 Index = int32(Row[1].Int);
        const FString& Kind = Row[4].Text;
        if (Section == 0)
        {
            const FMesh& Mesh = Character.Meshes[Index];
            const FString Check = Kind.StartsWith(TEXT("face_")) ? TEXT("dna") : TEXT("skin_lod");
            Out.Add({Check, Kind, Mesh.Component + TEXT(" (") + Mesh.Mesh + TEXT(")"), MeshDetail(Mesh, Kind, int32(Row[2].Int)), Kind != TEXT("many_influences")});
        }
        else if (Section == 1)
        {
            TArray<FString> Counts;
            for (const FMesh& Mesh : Character.Meshes)
            {
                Counts.Add(FString::Printf(TEXT("%s %d"), *Mesh.Component, Mesh.Lods.Num()));
            }
            Out.Add({TEXT("skin_lod"), Kind, TEXT("character"), FString::Printf(TEXT("its parts have different LOD counts (%s) and no LOD Sync component: they change LOD apart, and seams open"),
                                                                               *FString::Join(Counts, TEXT(", ")))});
        }
        else
        {
            const FGroom& Groom = Character.Grooms[Index];
            Out.Add({TEXT("groom"), Kind, Groom.Component, GroomDetail(Groom, Kind)});
        }
    }
    return Out;
}
} // namespace McpMetaHumanAudit
