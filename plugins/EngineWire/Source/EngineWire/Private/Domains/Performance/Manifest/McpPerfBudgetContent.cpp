// Copyright (c) 2025 EngineWire Contributors
//
// audit_budgets' mesh and light checks (McpPerfBudgets.h), over what the loaded level draws: its meshes (first-LOD
// triangles, Nanite) and its lights casting dynamic shadows; and the helpers its content checks share
// (McpPerfBudgetLevel.h).

#include "Domains/Performance/Manifest/McpPerfBudgets.h"
#include "Domains/Foliage/McpFoliageMeasure.h"
#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"

#include "Components/LightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/BridgeHelpers/Reflection/McpEnumName.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace McpPerfBudgets
{
void SetRows(const TSharedPtr<FJsonObject>& Row, const TCHAR* Field, TArray<TSharedPtr<FJsonValue>> Rows)
{
    constexpr int32 MaxRows = 20;
    if (Rows.Num() > MaxRows)
    {
        Row->SetNumberField(TEXT("moreNotShown"), Rows.Num() - MaxRows);
        // mcp-cap: reported (moreNotShown counts the rest)
        Rows.SetNum(MaxRows);
    }
    Row->SetArrayField(Field, Rows);
}

void AuditMeshes(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutTriangles,
                 TSharedPtr<FJsonObject>* OutNanite)
{
    const McpBudgetManifest::FValue* AllowNanite = Budgets.Find(TEXT("allowNanite"));
    const bool bNaniteDrawn = !AllowNanite || AllowNanite->Value != 0.0;
    struct FMesh
    {
        const UObject* Mesh;
        const AActor* Actor;
        int64 Triangles;
        bool bNanite;
        int32 Users;
    };
    TMap<const UObject*, FMesh> Meshes;
    const auto Note = [&Meshes](const UObject* Mesh, const AActor* Actor, int64 Triangles, bool bNanite) {
        ++Meshes.FindOrAdd(Mesh, FMesh{Mesh, Actor, Triangles, bNanite, 0}).Users; // the first component to draw it names it
    };
    ForEachComponent<UStaticMeshComponent>(World, [&Note](const AActor* Actor, UStaticMeshComponent* Component) {
        if (const UStaticMesh* Mesh = Component->GetStaticMesh())
        {
            // A Nanite mesh's first LOD is its fallback: what a platform without Nanite draws.
            Note(Mesh, Actor, Mesh->GetNumTriangles(0), MCP_STATIC_MESH_NANITE_ENABLED(Mesh));
        }
    });
    ForEachComponent<USkeletalMeshComponent>(World, [&Note](const AActor* Actor, USkeletalMeshComponent* Component) {
        USkeletalMesh* Mesh = MCP_SKELETAL_MESH_ASSET(Component);
        const FSkeletalMeshRenderData* Render = Mesh ? Mesh->GetResourceForRendering() : nullptr;
        if (Render && Render->LODRenderData.Num() > 0)
        {
            Note(Mesh, Actor, Render->LODRenderData[0].GetTotalFaces(), false);
        }
    });
    TArray<FMesh> Sorted;
    Meshes.GenerateValueArray(Sorted);
    Sorted.Sort([](const FMesh& L, const FMesh& R) { return L.Triangles > R.Triangles; });
    const auto MeshJson = [](const FMesh& Mesh) {
        TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
        Json->SetStringField(TEXT("mesh"), Mesh.Mesh->GetPathName());
        Json->SetNumberField(TEXT("triangles"), double(Mesh.Triangles));
        Json->SetStringField(TEXT("usedBy"), McpActorRef(Mesh.Actor));
        Json->SetNumberField(TEXT("components"), Mesh.Users);
        return MakeShared<FJsonValueObject>(Json);
    };
    if (OutTriangles)
    {
        // Rule set budgets keeps the offenders and the largest mesh the cap counts.
        TSharedPtr<FJsonObject> Row = AuditRow(TEXT("triangles"), TEXT("maxTrianglesPerMesh"), TEXT("triangles"), Budgets);
        Read.Facts.Add(TEXT("capped"), {McpDatalog::FValue::Symbol(TEXT("triangles"))});
        if (bNaniteDrawn)
        {
            Read.Facts.Add(TEXT("nanite_drawn"), {});
        }
        Read.List(Row, TEXT("offenders")).NoneCounted = TEXT("the loaded level draws no mesh this counts (static or skeletal, Nanite aside where it is drawn)");
        for (const FMesh& Mesh : Sorted)
        {
            Read.Item(Row, TEXT("offenders"), MeshJson(Mesh), double(Mesh.Triangles), Mesh.bNanite);
        }
        *OutTriangles = Row;
    }
    if (OutNanite)
    {
        TSharedPtr<FJsonObject> Row = AuditRow(TEXT("nanite"), TEXT("allowNanite"), TEXT("meshes"), Budgets);
        TArray<TSharedPtr<FJsonValue>> Nanite;
        for (const FMesh& Mesh : Sorted)
        {
            if (Mesh.bNanite)
            {
                Nanite.Add(MeshJson(Mesh));
            }
        }
        Row->SetNumberField(TEXT("measured"), Nanite.Num());
        Row->SetStringField(TEXT("measuredAs"), TEXT("Nanite meshes the loaded level draws"));
        if (AllowNanite)
        {
            Row->SetBoolField(TEXT("limit"), bNaniteDrawn);
            Read.Fact(Row, TEXT("allowed"), bNaniteDrawn ? 1 : 0);
            Read.Fact(Row, TEXT("used"), Nanite.Num() > 0 ? 1 : 0);
        }
        // Without Nanite each of these draws its fallback mesh instead, whose triangles the triangles check counts.
        SetRows(Row, bNaniteDrawn ? TEXT("meshes") : TEXT("offenders"), Nanite);
        *OutNanite = Row;
    }
}

TSharedPtr<FJsonObject> AuditShadowLights(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets)
{
    TSharedPtr<FJsonObject> Row = AuditRow(TEXT("shadow_lights"), TEXT("maxShadowCastingLights"), TEXT("lights"), Budgets);
    TArray<TSharedPtr<FJsonValue>> Lights;
    ForEachComponent<ULightComponent>(World, [&Lights](const AActor* Actor, ULightComponent* Light) {
        // Static lights bake their shadows; a hidden or disabled light draws none.
        if (Light->Mobility == EComponentMobility::Static || !Light->CastShadows || !Light->CastDynamicShadows || !Light->IsVisible() ||
            !Light->bAffectsWorld)
        {
            return;
        }
        TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
        Json->SetStringField(TEXT("actorName"), McpActorRef(Actor));
        Json->SetStringField(TEXT("light"), Light->GetClass()->GetName());
        Json->SetStringField(TEXT("mobility"), McpEnumName(Light->Mobility.GetValue()));
        Lights.Add(MakeShared<FJsonValueObject>(Json));
    });
    const int32 Count = Lights.Num();
    SetRows(Row, TEXT("lights"), Lights);
    Judge(Read, Row, Count);
    return Row;
}

void AuditFoliage(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>& OutCull, TSharedPtr<FJsonObject>& OutInstances)
{
    int64 Instances = 0;
    double Farthest = 0.0;
    int32 NeverCulled = 0;
    McpVegetation::MeasureFoliage(World, Instances, Farthest, NeverCulled);
    OutCull = AuditRow(TEXT("foliage_cull"), TEXT("maxFoliageCullDistanceCm"), TEXT("cm"), Budgets);
    Judge(Read, OutCull, Farthest);
    OutCull->SetNumberField(TEXT("neverCulled"), NeverCulled);
    Read.Fact(OutCull, TEXT("never_culled"), NeverCulled); // drawn as far as the camera sees: past any cull limit
    OutInstances = AuditRow(TEXT("foliage_instances"), TEXT("maxFoliageInstances"), TEXT("instances"), Budgets);
    Judge(Read, OutInstances, static_cast<double>(Instances));
}
} // namespace McpPerfBudgets
