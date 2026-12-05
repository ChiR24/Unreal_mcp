// Copyright (c) 2025 EngineWire Contributors
//
// audit_vegetation (McpVegetation.h): the instances of an area judged on the rules their growth keeps (no two of a
// layer colliding, none in shade it cannot grow in, each species' density), on the ground (standing on it, not on an
// obstacle or in the air), and on the project's budget manifest (cull distance, instance count, triangles of meshes
// Nanite does not draw) and wind (Nanite foliage that sways at every distance).

#include "Domains/Foliage/Vegetation/McpVegetation.h"
#include "Domains/Foliage/McpFoliageMeasure.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Foliage/McpFoliagePrivate.h"
#include "Engine/WindDirectionalSource.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include MCP_HIT_RESULT_HEADER
#include "Materials/Material.h"

namespace McpVegetation
{
namespace
{
TSharedPtr<FJsonObject> Tally(int32 Failed, int32 Checked, int32 Inconclusive = 0)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("checked"), Checked);
    Out->SetNumberField(TEXT("failed"), Failed);
    Out->SetNumberField(TEXT("inconclusive"), Inconclusive);
    return Out;
}

FString At(const FVector2D& Where)
{
    return FString::Printf(TEXT("(%.0f, %.0f)"), Where.X, Where.Y);
}

// Whether the type's mesh moves its vertices (wind is a world position offset in the material).
bool Sways(const UFoliageType* Type, const UStaticMesh* Mesh)
{
    TArray<UMaterialInterface*> Materials;
    if (const UFoliageType_InstancedStaticMesh* Ism = Cast<UFoliageType_InstancedStaticMesh>(Type))
    {
        Materials.Append(Ism->OverrideMaterials);
    }
    for (const FStaticMaterial& Slot : Mesh->GetStaticMaterials())
    {
        Materials.Add(Slot.MaterialInterface);
    }
    return Materials.ContainsByPredicate([](const UMaterialInterface* Material) {
        return Material && Material->GetMaterial() && Material->GetMaterial()->HasVertexPositionOffsetConnected();
    });
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld* World, const FAsk& Ask, const TArray<FStanding>& Standing, const TSharedPtr<FJsonObject>& Payload)
{
    TArray<TSharedPtr<FJsonValue>> Violations;
    const auto Violation = [&Violations](const TCHAR* Rule, const FString& What) {
        if (Violations.Num() < 50)
        {
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("rule"), Rule);
            Row->SetStringField(TEXT("where"), What);
            Violations.Add(MakeShared<FJsonValueObject>(Row));
        }
    };
    const auto Name = [&Ask](int32 Kind) { return FPaths::GetBaseFilename(Ask.TypePaths[Kind]); };
    TArray<FPlant> Plants;
    for (const FStanding& One : Standing)
    {
        Plants.Add({FVector2D(One.Location), One.Type, 0.0, One.Scale, true});
    }
    const FJudged Judged = Judge(Plants, Ask.Species, Ask.Rules);
    for (const FIntPoint& Pair : Judged.Collisions)
    {
        Violation(TEXT("overlap"), FString::Printf(TEXT("%s at %s and %s at %s, %.0f cm apart"), *Name(Plants[Pair.X].Species), *At(Plants[Pair.X].At),
                                                   *Name(Plants[Pair.Y].Species), *At(Plants[Pair.Y].At), FVector2D::Distance(Plants[Pair.X].At, Plants[Pair.Y].At)));
    }
    for (const FIntPoint& Pair : Judged.Shade)
    {
        Violation(TEXT("shade"), FString::Printf(TEXT("%s at %s under %s at %s"), *Name(Plants[Pair.X].Species), *At(Plants[Pair.X].At), *Name(Plants[Pair.Y].Species), *At(Plants[Pair.Y].At)));
    }
    int32 DensityFailed = 0, DensityChecked = 0;
    for (int32 Kind = 0; Kind < Ask.Types.Num(); ++Kind)
    {
        DensityChecked += Judged.Density[Kind] != 0 ? 1 : 0;
        if (Judged.Density[Kind] < 0)
        {
            ++DensityFailed;
            Violation(TEXT("density"), FString::Printf(TEXT("%s: %.1f a hectare, %s %.1f"), *Name(Kind), Judged.PerHectare[Kind], Judged.Density[Kind] == -1 ? TEXT("under") : TEXT("over"),
                                                       Judged.Density[Kind] == -1 ? Ask.Rules.MinPerHectare[Kind] : Ask.Rules.MaxPerHectare[Kind]));
        }
    }
    // On the ground: the first solid thing under each instance is ground, within tolerance of its base.
    const double Tolerance = FMath::Clamp(GetJsonNumberField(Payload, TEXT("groundToleranceCm"), 10.0), 0.1, 1000.0);
    const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(Standing.Num(), 20000));
    int32 GroundChecked = 0, GroundFailed = 0, GroundUnknown = 0;
    for (int32 Index = 0; Index < Standing.Num(); Index += Stride)
    {
        FHitResult Hit;
        bool bGround = false;
        ++GroundChecked;
        const FStanding& One = Standing[Index];
        if (!TraceGround(World, FVector2D(One.Location), Ask.Ground, Hit, bGround))
        {
            ++GroundUnknown;
            continue;
        }
        const double Off = One.Location.Z - Hit.ImpactPoint.Z;
        if (!bGround || FMath::Abs(Off) > Tolerance)
        {
            ++GroundFailed;
            Violation(TEXT("grounded"), !bGround ? FString::Printf(TEXT("%s at %s stands on '%s', not ground"), *Name(One.Type), *At(FVector2D(One.Location)), *Hit.GetActor()->GetActorLabel())
                                                 : FString::Printf(TEXT("%s at %s is %.0f cm %s the ground"), *Name(One.Type), *At(FVector2D(One.Location)), FMath::Abs(Off), Off > 0.0 ? TEXT("above") : TEXT("below")));
        }
    }
    // The budget manifest: what it does not set is not budgeted; a manifest that does not read leaves these undecided.
    McpBudgetManifest::FResolved Budgets;
    FString Code, Message;
    const bool bBudgets = McpBudgetManifest::ResolveForRequest(Payload, Budgets, Code, Message);
    const McpBudgetManifest::FValue* CullLimit = bBudgets ? Budgets.Find(TEXT("maxFoliageCullDistanceCm")) : nullptr;
    const McpBudgetManifest::FValue* TriangleLimit = bBudgets ? Budgets.Find(TEXT("maxTrianglesPerMesh")) : nullptr;
    const McpBudgetManifest::FValue* InstanceLimit = bBudgets ? Budgets.Find(TEXT("maxFoliageInstances")) : nullptr;
    const McpBudgetManifest::FValue* AllowNanite = bBudgets ? Budgets.Find(TEXT("allowNanite")) : nullptr;
    int32 CullFailed = 0, NaniteFailed = 0, NaniteChecked = 0, WindFailed = 0, WindChecked = 0;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Kind = 0; Kind < Ask.Types.Num(); ++Kind)
    {
        const UFoliageType* Type = Ask.Types[Kind];
        const UFoliageType_InstancedStaticMesh* Ism = Cast<UFoliageType_InstancedStaticMesh>(Type);
        UStaticMesh* Mesh = Ism ? Ism->GetStaticMesh() : nullptr;
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("foliageType"), Ask.TypePaths[Kind]);
        Row->SetNumberField(TEXT("instances"), Judged.Count[Kind]);
        Row->SetNumberField(TEXT("perHectare"), FMath::RoundToDouble(Judged.PerHectare[Kind] * 10.0) / 10.0);
        Row->SetNumberField(TEXT("layer"), Ask.Species[Kind].Layer);
        Row->SetNumberField(TEXT("collisionRadiusCm"), Ask.Species[Kind].CollisionRadiusCm);
        Row->SetNumberField(TEXT("cullDistanceCm"), Type->CullDistance.Max);
        if (CullLimit && (Type->CullDistance.Max <= 0 || Type->CullDistance.Max > CullLimit->Value))
        {
            ++CullFailed;
            Violation(TEXT("cull"), Type->CullDistance.Max <= 0 ? FString::Printf(TEXT("%s is never culled (budget %.0f cm)"), *Name(Kind), CullLimit->Value)
                                                                : FString::Printf(TEXT("%s draws to %d cm, past the budget's %.0f"), *Name(Kind), Type->CullDistance.Max, CullLimit->Value));
        }
        if (Mesh)
        {
            const bool bNanite = MCP_STATIC_MESH_NANITE_ENABLED(Mesh);
            const bool bDrawsFallback = !bNanite || (AllowNanite && AllowNanite->Value == 0.0);
            const int32 Triangles = Mesh->GetNumTriangles(0);
            Row->SetBoolField(TEXT("nanite"), bNanite);
            Row->SetNumberField(TEXT("triangles"), Triangles);
            NaniteChecked += TriangleLimit && bDrawsFallback ? 1 : 0;
            if (TriangleLimit && bDrawsFallback && Triangles > TriangleLimit->Value)
            {
                ++NaniteFailed;
                Violation(TEXT("nanite"), FString::Printf(TEXT("%s draws %d triangles without Nanite, over %.0f"), *Name(Kind), Triangles, TriangleLimit->Value));
            }
            const bool bSways = Sways(Type, Mesh);
            Row->SetBoolField(TEXT("swaysInWind"), bSways);
#if MCP_HAS_FOLIAGE_WPO_DISABLE_DISTANCE
            // Wind on Nanite foliage is a world position offset evaluated for every instance in view: limit how far.
            Row->SetNumberField(TEXT("wpoDisableDistanceCm"), Type->WorldPositionOffsetDisableDistance);
            WindChecked += bSways ? 1 : 0;
            if (bSways && bNanite && Type->WorldPositionOffsetDisableDistance <= 0)
            {
                ++WindFailed;
                Violation(TEXT("wind"), FString::Printf(TEXT("%s is Nanite and sways at every distance: give it a wpoDisableDistanceCm"), *Name(Kind)));
            }
#endif
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    int64 Instances = 0;
    double Farthest = 0.0;
    int32 NeverCulled = 0;
    MeasureFoliage(World, Instances, Farthest, NeverCulled);
    const bool bInstancesOver = InstanceLimit && Instances > InstanceLimit->Value;
    if (bInstancesOver)
    {
        Violation(TEXT("instances"), FString::Printf(TEXT("the level holds %lld foliage instances, over %.0f"), Instances, InstanceLimit->Value));
    }
    int32 WindSources = 0;
    for (TActorIterator<AWindDirectionalSource> It(World); It; ++It)
    {
        ++WindSources;
    }

    const FZoneJudgement Zoned = JudgeZones(World, Ask, Standing, Payload);
    for (const FString& What : Zoned.Violations)
    {
        Violation(TEXT("zones"), What);
    }

    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    Rules->SetObjectField(TEXT("zones"), Tally(Zoned.Failed, Zoned.Checked, Zoned.Undecided));
    Rules->SetObjectField(TEXT("overlap"), Tally(Judged.Collisions.Num(), Plants.Num()));
    Rules->SetObjectField(TEXT("shade"), Tally(Judged.Shade.Num(), Plants.Num()));
    Rules->SetObjectField(TEXT("density"), Tally(DensityFailed, DensityChecked));
    Rules->SetObjectField(TEXT("grounded"), Tally(GroundFailed, GroundChecked, GroundUnknown));
    Rules->SetObjectField(TEXT("cull"), Tally(CullFailed, CullLimit ? Ask.Types.Num() : 0, bBudgets ? 0 : 1));
    Rules->SetObjectField(TEXT("instances"), Tally(bInstancesOver ? 1 : 0, InstanceLimit ? 1 : 0, bBudgets ? 0 : 1));
    Rules->SetObjectField(TEXT("nanite"), Tally(NaniteFailed, NaniteChecked, bBudgets ? 0 : 1));
    Rules->SetObjectField(TEXT("wind"), Tally(WindFailed, WindChecked));
    const int32 Failed = Judged.Collisions.Num() + Judged.Shade.Num() + DensityFailed + GroundFailed + CullFailed + (bInstancesOver ? 1 : 0) + NaniteFailed + WindFailed + Zoned.Failed;
    const int32 Undecided = Zoned.Undecided + GroundUnknown + (bBudgets ? 0 : 1) + (Plants.Num() == 0 ? 1 : 0);

    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : Undecided > 0 ? TEXT("inconclusive") : TEXT("pass"));
    Out->SetNumberField(TEXT("instances"), Plants.Num());
    Out->SetNumberField(TEXT("failed"), Failed);
    Out->SetNumberField(TEXT("inconclusive"), Undecided);
    Out->SetObjectField(TEXT("rules"), Rules);
    Out->SetArrayField(TEXT("species"), Rows);
    Out->SetArrayField(TEXT("violations"), Violations);
    Out->SetNumberField(TEXT("levelInstances"), static_cast<double>(Instances));
    Out->SetNumberField(TEXT("windSources"), WindSources);
    Out->SetNumberField(TEXT("groundSampleStride"), Stride);
    if (!bBudgets)
    {
        Out->SetStringField(TEXT("budgetsUnread"), Message);
    }
    if (Plants.Num() == 0)
    {
        Out->SetStringField(TEXT("why"), TEXT("no instance of the species stands in the area: nothing to judge"));
    }
    return Out;
}
} // namespace McpVegetation
