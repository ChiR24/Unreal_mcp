// Copyright (c) 2025 EngineWire Contributors
//
// audit_placement's content kinds: what a level shows that was never finished. A slot left on the engine's default
// grid, a label still reading "Text" and an actor pasted twice in the same place each read as slop in the game, and
// each was found only by flying the camera around a level. The change watch runs the same checks on every actor a
// call changes (McpChangeWatch.cpp). Each actor is read here as facts; rule set content (Resources/Rules/content.dl)
// judges them, and the findings render in the order the checks always listed them.

#include "Domains/ControlActor/Placement/Audit/McpAuditFinding.h"

#include "Domains/ControlActor/Placement/Audit/McpAuditCache.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"

#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "GameFramework/Actor.h"

namespace
{
// What an actor draws and where, so a copy pasted onto the original matches it and nothing else does: the class,
// the meshes it shows, and its transform to half a centimetre, a tenth of a degree and a thousandth of scale.
FString DrawnKey(const AActor* Actor)
{
    TArray<FString> Meshes;
    TInlineComponentArray<UStaticMeshComponent*> Parts(Actor);
    for (const UStaticMeshComponent* Part : Parts)
    {
        if (McpPlacement::IsDrawnPart(Part) && Part->GetStaticMesh())
        {
            Meshes.Add(Part->GetStaticMesh()->GetPathName());
        }
    }
    if (Meshes.Num() == 0)
    {
        return FString();
    }
    Meshes.Sort();
    const FTransform Transform = Actor->GetActorTransform();
    const FVector Location = Transform.GetLocation() * 2.0;
    const FRotator Rotation = Transform.Rotator() * 10.0;
    const FVector Scale = Transform.GetScale3D() * 1000.0;
    FString Key = Actor->GetClass()->GetPathName() + TEXT("|") + FString::Join(Meshes, TEXT(","));
    for (const double Value : {Location.X, Location.Y, Location.Z, Rotation.Pitch, Rotation.Yaw, Rotation.Roll, Scale.X, Scale.Y, Scale.Z})
    {
        Key += TEXT("|") + LexToString(static_cast<int64>(FMath::RoundToDouble(Value)));
    }
    return Key;
}

double ContentBoundsSize(const AActor* Actor)
{
    FVector Origin, Extent;
    Actor->GetActorBounds(true, Origin, Extent);
    return 2.0 * Extent.GetMax();
}
} // namespace

namespace McpContentAudit
{
// Where every part stands (a part moved inside its actor counts, and its bounds catch a new mesh) and what each draws:
// assets, not component objects, summed per part, so a construction script rebuilding the same parts reads unchanged.
void Fingerprint(const AActor* Actor, uint32& OutWhere, uint32& OutDrawn, FVector4* OutStood)
{
    const FBox Stands = OutStood ? McpPlacement::StandingBounds(*Actor) : FBox(ForceInit);
    if (Stands.IsValid)
    {
        *OutStood = FVector4(Actor->GetActorLocation(), Stands.Min.Z);
    }
    OutWhere = GetTypeHash(Actor->GetActorLocation());
    OutDrawn = 0;
    TInlineComponentArray<UPrimitiveComponent*> Parts(Actor);
    for (const UPrimitiveComponent* Part : Parts)
    {
        const FTransform& Transform = Part->GetComponentTransform();
        uint32 Where = HashCombine(GetTypeHash(Transform.GetLocation()), GetTypeHash(Transform.Rotator().Euler()));
        OutWhere += HashCombine(HashCombine(Where, GetTypeHash(Transform.GetScale3D())), GetTypeHash(Part->Bounds.BoxExtent));
        uint32 Drawn = (Part->IsVisible() ? 2u : 0u) | (Part->bHiddenInGame ? 1u : 0u);
        if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(Part))
        {
            Drawn = HashCombine(Drawn, PointerHash(Static->GetStaticMesh()));
        }
        if (const UMeshComponent* Mesh = Cast<UMeshComponent>(Part))
        {
            for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
            {
                Drawn = HashCombine(Drawn, PointerHash(Mesh->GetMaterial(Slot)));
            }
        }
        if (const UTextRenderComponent* Text = Cast<UTextRenderComponent>(Part))
        {
            Drawn = HashCombine(Drawn, GetTypeHash(Text->Text.ToString()));
        }
        OutDrawn += Drawn;
    }
}

const AActor* FindTwin(const AActor* Actor)
{
    UWorld* World = Actor ? Actor->GetWorld() : nullptr;
    const FString Key = World ? DrawnKey(Actor) : FString();
    if (Key.IsEmpty())
    {
        return nullptr;
    }
    const FVector Location = Actor->GetActorLocation();
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        // The location first: building a key for every actor in the level, for each one a call changed, is the cost.
        // Another team's copy in the same place is not told of to a caller held to paths, as the level audit's
        // duplicates are found among its own actors only (MergeContent).
        if (*It != Actor && !It->IsHidden() && FVector::DistSquared(It->GetActorLocation(), Location) < 1.0 &&
            McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) && DrawnKey(*It) == Key)
        {
            return *It;
        }
    }
    return nullptr;
}

FString DuplicateIssue(const AActor* Copy, const AActor* Original)
{
    return FString::Printf(
        TEXT("'%s' is a copy of '%s' in the same place, drawing the same meshes, so both are drawn and every face z-fights with its twin: delete one."),
        *McpActorRef(Copy), *McpActorRef(Original));
}

bool MergeContent(UWorld* World, const FString& NameFilter, TArray<FMcpPlacementFinding>& Findings,
                  TMap<const AActor*, int32>& FindingIndex, McpAuditCache::FSession& Cache, FString& OutError)
{
    TArray<AActor*> InScope;
    McpDatalog::FFactSet Facts;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        AActor* Actor = *It;
        if (Actor && !Actor->IsHidden() && McpCapabilityPrincipal::ActiveRequestPermitsObject(Actor))
        {
            const FString Key = DrawnKey(Actor);
            if (!Key.IsEmpty())
            {
                Facts.Add(TEXT("drawn_key"), {McpDatalog::FValue::Number(InScope.Num()), McpDatalog::FValue::Symbol(Key)});
            }
            InScope.Add(Actor);
        }
    }
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("content"), Facts, Rules, OutError))
    {
        return false;
    }
    TMap<int32, int32> Originals;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("duplicate")))
    {
        Originals.Add(int32(Row[0].Int), int32(Row[1].Int));
    }
    for (int32 A = 0; A < InScope.Num(); ++A)
    {
        AActor* Actor = InScope[A];
        TArray<FIssue> Issues;
        if (const int32* Original = Originals.Find(A))
        {
            Issues.Add({TEXT("duplicate"), FString(), DuplicateIssue(Actor, InScope[*Original]), ContentBoundsSize(Actor)});
        }
        if (!McpActorNameContains(Actor, NameFilter))
        {
            continue;
        }
        const TSharedRef<const McpAuditCache::FActorAudit> Audit = Cache.Of(Actor);
        if (!Audit->ContentError.IsEmpty())
        {
            OutError = Audit->ContentError;
            return false;
        }
        Issues.Append(Audit->Issues);
        if (Issues.Num() == 0)
        {
            continue;
        }
        Issues.Sort([](const FIssue& A, const FIssue& B) { return A.Size > B.Size; });
        const int32* Existing = FindingIndex.Find(Actor);
        FMcpPlacementFinding& Finding = Existing ? Findings[*Existing] : Findings.AddDefaulted_GetRef();
        if (!Existing)
        {
            Finding.ActorName = McpActorRef(Actor);
            FindingIndex.Add(Actor, Findings.Num() - 1);
        }
        for (const FIssue& Issue : Issues)
        {
            const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("kind"), Issue.Kind);
            if (!Issue.Component.IsEmpty())
            {
                Entry->SetStringField(TEXT("component"), Issue.Component);
            }
            if (!Issue.Cause.IsEmpty())
            {
                Entry->SetStringField(TEXT("cause"), Issue.Cause);
            }
            Entry->SetStringField(TEXT("issue"), Issue.Issue);
            Finding.ContentIssues.Add(MakeShared<FJsonValueObject>(Entry));
            Finding.ContentKinds.AddUnique(Issue.Kind);
        }
        if (Finding.Kind.IsEmpty())
        {
            Finding.Kind = Issues[0].Kind;
            Finding.Issue = Issues[0].Issue;
            Finding.Severity = Issues[0].Size;
        }
        else
        {
            Finding.Issue += TEXT(" It also shows unfinished content: see contentIssues.");
        }
    }
    return true;
}
} // namespace McpContentAudit
