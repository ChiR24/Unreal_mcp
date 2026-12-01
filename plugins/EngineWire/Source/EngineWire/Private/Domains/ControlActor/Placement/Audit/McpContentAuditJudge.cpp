// Copyright (c) 2025 EngineWire Contributors
//
// audit_placement's content kinds per actor (McpAuditFinding.h): each actor read as facts, its slots' materials, its
// texts, the usage flags its materials lack, and what McpContentAuditBroken.cpp reads of its bodies and poses; rule set
// content (Resources/Rules/content.dl) judges them in two passes, the sweeps between, and the findings render in the
// order the checks always listed them: the landscape, each part's slots and text, the usage flags, each part's body.

#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"
#include "Domains/ControlActor/Placement/Audit/McpContentAuditRead.h"

#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/SystemControl/McpSystemPrivate.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/Render/McpDrawnMaterial.h"
#include "GameFramework/Actor.h"
#include "LandscapeProxy.h"

namespace McpContentAudit
{
int32 FContentRead::Material(const UMaterialInterface* Material)
{
    if (const int32* Known = MaterialIds.Find(Material))
    {
        return *Known;
    }
    const int32 Id = Materials.Add(Material);
    MaterialIds.Add(Material, Id);
    const McpDrawnMaterial::FDrawn Drawn = McpDrawnMaterial::Read(Material);
    const McpDatalog::FValue M = McpDatalog::FValue::Number(Id);
    if (Drawn.bNone)
    {
        Facts.Add(TEXT("no_material"), {M});
        return Id;
    }
    if (Drawn.bGridBase)
    {
        Facts.Add(TEXT("grid_base"), {M});
    }
    Facts.Add(TEXT("domain"), {M, McpDatalog::FValue::Symbol(Drawn.Domain)});
    if (Drawn.bCompiled)
    {
        Facts.Add(TEXT("compiled"), {M, McpDatalog::FValue::Number(Drawn.Errors), McpDatalog::FValue::Number(Drawn.bShaderMap ? 1 : 0)});
    }
    return Id;
}

namespace
{
McpDatalog::FValue ContentNumber(int64 V)
{
    return McpDatalog::FValue::Number(V);
}

void ReadUnfinished(const AActor* Actor, FContentRead& Read)
{
    const int32 A = Read.Actors.Num();
    FContentRead::FActor& Entry = Read.Actors.AddDefaulted_GetRef();
    Entry.Actor = Actor;
    TInlineComponentArray<UPrimitiveComponent*> Parts(Actor);
    Entry.Parts.Append(Parts);
    // A landscape with no material of its own draws the grid over all of it (ALandscapeProxy::GetLandscapeMaterial).
    if (const ALandscapeProxy* Landscape = Cast<ALandscapeProxy>(Actor))
    {
        Read.Facts.Add(TEXT("landscape"), {ContentNumber(A), ContentNumber(Read.Material(Landscape->GetLandscapeMaterial()))});
    }
    for (int32 P = 0; P < Parts.Num(); ++P)
    {
        const UPrimitiveComponent* Part = Parts[P];
        if (!McpPlacement::IsDrawnPart(Part))
        {
            continue;
        }
        Read.Facts.Add(TEXT("part"), {ContentNumber(A), ContentNumber(P)});
        if (const UMeshComponent* Mesh = Cast<UMeshComponent>(Part))
        {
            const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Mesh);
            for (int32 Slot = 0; (!Static || Static->GetStaticMesh()) && Slot < Mesh->GetNumMaterials(); ++Slot)
            {
                Read.Facts.Add(TEXT("slot"), {ContentNumber(A), ContentNumber(P), ContentNumber(Slot), ContentNumber(Read.Material(Mesh->GetMaterial(Slot)))});
            }
        }
        else if (const UTextRenderComponent* Text = Cast<UTextRenderComponent>(Part))
        {
            Read.Facts.Add(TEXT("text"), {ContentNumber(A), ContentNumber(P), McpDatalog::FValue::Symbol(Text->Text.ToString())});
        }
    }
    // A slot drawn right in the editor can still draw the grid in play and in a cooked game: a usage flag its mesh
    // needs (instanced, spline, skeletal, Nanite) that the editor set when it drew the mesh but that is not saved.
    Entry.Usage = McpSystemControlHandlers::McpMissingMaterialUsage(const_cast<AActor*>(Actor));
    for (int32 K = 0; K < Entry.Usage.Num(); ++K)
    {
        Read.Facts.Add(TEXT("usage"), {ContentNumber(A), ContentNumber(K), ContentNumber(Entry.Usage[K]->AsObject()->HasField(TEXT("unsaved")) ? 1 : 0)});
    }
    ReadBroken(*Actor, A, Read);
}

FIssue Render(const FContentRead& Read, const TMap<TPair<int32, int32>, int32>& FirstPush, const TArray<McpDatalog::FValue>& Row)
{
    const FContentRead::FActor& Entry = Read.Actors[Row[0].Int];
    const int32 Section = int32(Row[1].Int), P = int32(Row[2].Int), Sub = int32(Row[3].Int);
    const FString Kind = Row[4].Text, Cause = Row[5].Text;
    if (Section == 0)
    {
        FVector Origin, Extent;
        Entry.Actor->GetActorBounds(true, Origin, Extent);
        const UMaterialInterface* Material = CastChecked<ALandscapeProxy>(Entry.Actor)->GetLandscapeMaterial();
        return {Kind, FString(), TEXT("The landscape ") + McpDrawnMaterial::GridSentence(Cause, Material), 2.0 * Extent.GetMax(), Cause};
    }
    if (Section == 2)
    {
        const TSharedPtr<FJsonObject>& Usage = Entry.Usage[P]->AsObject();
        const FString Component = Usage->GetStringField(TEXT("component"));
        const UPrimitiveComponent* const* Part = Entry.Parts.FindByPredicate([&Component](const UPrimitiveComponent* C) { return C->GetName() == Component; });
        return {Kind, Component, FString::Printf(
            TEXT("'%s' draws %s, which lacks the %s usage flag on disk (%s%s): play and a cooked game draw the default grid there. Save "
                 "the material with %s set (system_control validate_assets materialUsage lists every such flag)."),
            *Component, *Usage->GetStringField(TEXT("material")), *Usage->GetStringField(TEXT("usage")), *Usage->GetStringField(TEXT("property")),
            Cause == TEXT("usage_unsaved") ? TEXT(", set in the editor but not saved") : TEXT(""), *Usage->GetStringField(TEXT("property"))),
            Part ? PartSize(*Part) : 0.0, Cause};
    }
    const UPrimitiveComponent* Part = Entry.Parts[P];
    if (Kind == TEXT("default_material"))
    {
        const UMaterialInterface* Material = CastChecked<UMeshComponent>(Part)->GetMaterial(Sub);
        return {Kind, Part->GetName(), FString::Printf(TEXT("'%s' slot %d %s"), *Part->GetName(), Sub, *McpDrawnMaterial::GridSentence(Cause, Material)), PartSize(Part), Cause};
    }
    if (Kind == TEXT("placeholder_text"))
    {
        return {Kind, Part->GetName(), FString::Printf(
            TEXT("'%s' still reads the engine default \"Text\": give it its label, or an empty text when a script writes it in play."), *Part->GetName()),
            CastChecked<UTextRenderComponent>(Part)->WorldSize * Part->GetComponentScale().GetMax()};
    }
    const int32* First = Kind == TEXT("physics_start_penetration") ? FirstPush.Find({int32(Row[0].Int), P}) : nullptr;
    const FContentRead::FPush* Push = First ? Read.Pushes.Find({int32(Row[0].Int), P, *First}) : nullptr;
    return {Kind, Part->GetName(), BrokenSentence(Kind, *Part, Push), Push ? Push->Distance : PartSize(Part)};
}
} // namespace

bool FindUnfinished(TArrayView<const AActor* const> Actors, TArray<TArray<FIssue>>& Out, FString& OutError)
{
    FContentRead Read;
    for (const AActor* Actor : Actors)
    {
        ReadUnfinished(Actor, Read);
    }
    Read.Facts.Add(TEXT("setting"), {McpDatalog::FValue::Symbol(TEXT("flipped")), McpDatalog::FValue::Float(0.01)});
    Read.Facts.Add(TEXT("setting"), {McpDatalog::FValue::Symbol(TEXT("penetration")), McpDatalog::FValue::Float(1.0)});
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("content"), Read.Facts, Rules, OutError))
    {
        return false;
    }
    // The second pass: the sweeps the rules asked for, in the order the checks ran them.
    TArray<McpDatalog::FFact> Swept;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("sweep")))
    {
        Sweep(int32(Row[0].Int), int32(Row[1].Int), Read, Swept);
    }
    if (Swept.Num() > 0)
    {
        Rules.Apply(Swept, {});
    }
    TMap<TPair<int32, int32>, int32> FirstPush;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("first_push")))
    {
        FirstPush.Add({int32(Row[0].Int), int32(Row[1].Int)}, int32(Row[2].Int));
    }
    Out.SetNum(Actors.Num());
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        Out[Row[0].Int].Add(Render(Read, FirstPush, Row));
    }
    return true;
}

bool FindUnfinished(const AActor* Actor, TArray<FIssue>& Out, FString& OutError)
{
    TArray<TArray<FIssue>> Each;
    const AActor* const One[] = {Actor};
    if (!FindUnfinished(One, Each, OutError))
    {
        return false;
    }
    Out.Append(MoveTemp(Each[0]));
    return true;
}
} // namespace McpContentAudit
