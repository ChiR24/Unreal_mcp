// Copyright (c) 2025 EngineWire Contributors
//
// audit_decals (McpWeathering.h): each decal judged as it stands. Its material is a decal material; its box reaches a
// surface along its projection (+X), where the surface's drawn triangles are; it meets that surface square enough not
// to smear (facing); the surface takes decals; and no two decals of one sort order with different materials overlap on
// the same surface, whose draw order the renderer would leave to chance. With wear, no two decals of layers kept apart
// stand in side by side cells (McpWeatherWear.cpp).

#include "Domains/Environment/Decals/McpWeathering.h"

#include "Components/DecalComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Environment/Decals/McpDecalPlacement.h"
#include "Engine/DecalActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include MCP_HIT_RESULT_HEADER

namespace McpWeathering
{
namespace
{
TSharedPtr<FJsonObject> Tally(int32 Failed, int32 Checked)
{
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetNumberField(TEXT("checked"), Checked);
    Out->SetNumberField(TEXT("failed"), Failed);
    return Out;
}

struct FJudgedDecal
{
    const ADecalActor* Decal = nullptr;
    bool bSurface = false;
    const AActor* Surface = nullptr;
    double Facing = 0.0;
    FBox Box = FBox(ForceInit);
};
} // namespace

TSharedPtr<FJsonObject> AuditDecals(UWorld* World, const TArray<ADecalActor*>& Decals, const TSharedPtr<FJsonObject>& Payload)
{
    const double MaxFacing = FMath::Clamp(GetJsonNumberField(Payload, TEXT("maxFacingDeg"), 30.0), 0.0, 89.0);
    TArray<TSharedPtr<FJsonValue>> Violations, Rows;
    const auto Violation = [&Violations](const TCHAR* Rule, const FString& What) {
        if (Violations.Num() < 50)
        {
            const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("rule"), Rule);
            Row->SetStringField(TEXT("where"), What);
            Violations.Add(MakeShared<FJsonValueObject>(Row));
        }
    };
    int32 MaterialFailed = 0, SurfaceFailed = 0, FacingFailed = 0, ReceiveFailed = 0, SortFailed = 0, Surfaced = 0;
    McpDecalPlacement::FDrawnMeshes Meshes;
    TArray<FJudgedDecal> Judged;
    for (const ADecalActor* Decal : Decals)
    {
        const UDecalComponent* Component = Decal->GetDecal();
        FJudgedDecal& One = Judged.AddDefaulted_GetRef();
        One.Decal = Decal;
        const FString Name = Decal->GetActorLabel();
        const UMaterialInterface* Material = Component ? Component->GetDecalMaterial() : nullptr;
        if (!Material || !Material->GetMaterial() || Material->GetMaterial()->MaterialDomain != MD_DeferredDecal)
        {
            ++MaterialFailed;
            Violation(TEXT("material"), FString::Printf(TEXT("'%s' has %s"), *Name, Material ? *FString::Printf(TEXT("%s, not a decal material"), *Material->GetName()) : TEXT("no material")));
        }
        if (!Component)
        {
            continue;
        }
        const FTransform Transform = Component->GetComponentTransform();
        const FVector Projects = Transform.GetUnitAxis(EAxis::X);
        const double Reach = Component->DecalSize.X * Transform.GetScale3D().X;
        One.Box = Component->Bounds.GetBox();
        // Along the projection through the whole box, to the triangles drawn there (collision can stand off them).
        const FVector Start = Transform.GetLocation() - Projects * Reach, End = Transform.GetLocation() + Projects * Reach;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(McpAuditDecals), true);
        FHitResult Hit;
        FVector Point;
        bool bMet = false;
        for (int32 Tries = 0; Tries < 8 && !bMet && World->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params); ++Tries)
        {
            bMet = McpDecalPlacement::DrawnHit(Hit, Start, End, Meshes, Point) != McpDecalPlacement::EDrawnHit::Missed;
            Params.AddIgnoredComponent(Hit.GetComponent());
        }
        const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Name);
        Row->SetNumberField(TEXT("sortOrder"), Component->SortOrder);
        if (!bMet)
        {
            ++SurfaceFailed;
            Violation(TEXT("surface"), FString::Printf(TEXT("'%s' projects onto nothing within its %.0f cm depth"), *Name, 2.0 * Reach));
            Rows.Add(MakeShared<FJsonValueObject>(Row));
            continue;
        }
        ++Surfaced;
        One.bSurface = true;
        One.Surface = Hit.GetActor();
        One.Facing = FacingDeg(Projects, Hit.ImpactNormal);
        Row->SetStringField(TEXT("surface"), One.Surface ? One.Surface->GetActorLabel() : FString());
        Row->SetNumberField(TEXT("facingDeg"), FMath::RoundToDouble(One.Facing * 10.0) / 10.0);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        if (One.Facing > MaxFacing)
        {
            ++FacingFailed;
            Violation(TEXT("facing"), FString::Printf(TEXT("'%s' meets '%s' %.0f degrees off square: it smears"), *Name, *Row->GetStringField(TEXT("surface")), One.Facing));
        }
        if (Hit.GetComponent() && !Hit.GetComponent()->bReceivesDecals)
        {
            ++ReceiveFailed;
            Violation(TEXT("receives"), FString::Printf(TEXT("'%s' lands on '%s', which does not receive decals"), *Name, *Row->GetStringField(TEXT("surface"))));
        }
    }
    for (int32 A = 0; A < Judged.Num(); ++A)
    {
        for (int32 B = A + 1; B < Judged.Num(); ++B)
        {
            const UDecalComponent* CA = Judged[A].Decal->GetDecal();
            const UDecalComponent* CB = Judged[B].Decal->GetDecal();
            if (Judged[A].bSurface && Judged[B].bSurface && Judged[A].Surface == Judged[B].Surface && CA->SortOrder == CB->SortOrder &&
                CA->GetDecalMaterial() != CB->GetDecalMaterial() && Judged[A].Box.Intersect(Judged[B].Box))
            {
                ++SortFailed;
                Violation(TEXT("sort"), FString::Printf(TEXT("'%s' and '%s' overlap with sort order %d and different materials"), *Judged[A].Decal->GetActorLabel(),
                                                        *Judged[B].Decal->GetActorLabel(), CA->SortOrder));
            }
        }
    }
    // Wear layers kept apart, judged on the cells the decals stand in.
    TArray<const ADecalActor*> Standing;
    TArray<const AActor*> Surfaces;
    for (const FJudgedDecal& One : Judged)
    {
        Standing.Add(One.Decal);
        Surfaces.Add(One.bSurface ? One.Surface : nullptr);
    }
    int32 WearChecked = 0;
    TArray<FString> WearWhy;
    const int32 WearFailed = JudgeWear(Standing, Surfaces, Payload, WearChecked, WearWhy);
    for (const FString& What : WearWhy)
    {
        Violation(TEXT("wear"), What);
    }
    const TSharedPtr<FJsonObject> Rules = MakeShared<FJsonObject>();
    if (Payload->HasField(TEXT("wear")))
    {
        Rules->SetObjectField(TEXT("wear"), Tally(WearFailed, WearChecked));
    }
    Rules->SetObjectField(TEXT("material"), Tally(MaterialFailed, Decals.Num()));
    Rules->SetObjectField(TEXT("surface"), Tally(SurfaceFailed, Decals.Num()));
    Rules->SetObjectField(TEXT("facing"), Tally(FacingFailed, Surfaced));
    Rules->SetObjectField(TEXT("receives"), Tally(ReceiveFailed, Surfaced));
    Rules->SetObjectField(TEXT("sort"), Tally(SortFailed, Surfaced));
    const int32 Failed = MaterialFailed + SurfaceFailed + FacingFailed + ReceiveFailed + SortFailed + WearFailed;
    const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetStringField(TEXT("verdict"), Failed > 0 ? TEXT("fail") : Decals.Num() == 0 ? TEXT("inconclusive") : TEXT("pass"));
    Out->SetNumberField(TEXT("decals"), Decals.Num());
    Out->SetNumberField(TEXT("failed"), Failed);
    Out->SetObjectField(TEXT("rules"), Rules);
    Out->SetArrayField(TEXT("decalRows"), Rows);
    Out->SetArrayField(TEXT("violations"), Violations);
    return Out;
}

bool HandleAuditDecals(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is open to audit."), TEXT("NO_WORLD"));
        return true;
    }
    FWearSpec Wear;
    bool bWear = false;
    FString Why;
    if (!ReadWear(Payload, Wear, bWear, Why) && bWear)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // The decals named, else every decal in the area, else every decal in the level.
    TArray<ADecalActor*> Decals;
    for (const FString& Name : McpGetStringListField(Payload, TEXT("decals"), TEXT("")))
    {
        ADecalActor* Decal = Cast<ADecalActor>(FindActorByNameInWorldForMcp(World, Name, true));
        if (!Decal)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No decal actor '%s'."), *Name), TEXT("ACTOR_NOT_FOUND"));
            return true;
        }
        Decals.AddUnique(Decal);
    }
    const TSharedPtr<FJsonObject>* Area = nullptr;
    const bool bArea = Payload->TryGetObjectField(TEXT("area"), Area) && Area;
    const FBox Box = bArea ? FBox(ExtractVectorField(*Area, TEXT("min"), FVector::ZeroVector), ExtractVectorField(*Area, TEXT("max"), FVector::ZeroVector)) : FBox(ForceInit);
    const bool bNamed = Payload->HasField(TEXT("decals"));
    for (TActorIterator<ADecalActor> It(World); It && !bNamed; ++It)
    {
        if (!bArea || Box.IsInsideOrOn(It->GetActorLocation()))
        {
            Decals.Add(*It);
        }
    }
    const TSharedPtr<FJsonObject> Result = AuditDecals(World, Decals, Payload);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Audited %d decal(s): %s (%d rule(s) broken)."), Decals.Num(),
                                                                          *Result->GetStringField(TEXT("verdict")), static_cast<int32>(Result->GetNumberField(TEXT("failed")))), Result);
    return true;
}
} // namespace McpWeathering
