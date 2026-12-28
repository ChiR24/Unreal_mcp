#include "Domains/ControlActor/Placement/McpPartPlacement.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"

#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "GameFramework/Actor.h"
#include "Engine/StaticMesh.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"

// The replies built from a part audit: the warnings an SCS edit carries, and audit_placement's
// Blueprint mode.
namespace McpPartPlacement
{
namespace
{
constexpr int32 MaxReported = 8;
} // namespace

TSharedPtr<FJsonObject> IssueToJson(const FPartIssue& Issue)
{
    TSharedPtr<FJsonObject> Object = MakeShared<FJsonObject>();
    Object->SetStringField(TEXT("componentName"), Issue.Component);
    Object->SetStringField(TEXT("kind"), Issue.Kind);
    if (!Issue.Other.IsEmpty())
    {
        Object->SetStringField(TEXT("otherComponent"), Issue.Other);
        Object->SetNumberField(TEXT("insideShare"), McpRoundTo(Issue.InsideShare, 100.0));
    }
    Object->SetNumberField(TEXT("depth"), McpRoundTo(Issue.Depth, 10.0));
    Object->SetStringField(TEXT("issue"), Issue.Issue);
    return Object;
}

void NoteParts(AActor* Actor, const TSet<FString>& Focus, TArray<FString>& OutNotes)
{
    TArray<FString> Hidden;
    TInlineComponentArray<UStaticMeshComponent*> Meshes(Actor);
    for (const UStaticMeshComponent* Mesh : Meshes)
    {
        if (Mesh && Mesh->GetStaticMesh() && !Mesh->IsVisible() && !Mesh->IsA<UInstancedStaticMeshComponent>() &&
            !Mesh->ComponentHasTag(TEXT("mcp.placement.ok")) && (Focus.Num() == 0 || Focus.Contains(Mesh->GetName())))
        {
            Hidden.Add(Mesh->GetName());
        }
    }
    if (Hidden.Num() > 0)
    {
        const TArray<FString> Named(Hidden.GetData(), FMath::Min(6, Hidden.Num()));
        OutNotes.Add(FString::Printf(
            TEXT("%d part(s) hidden as the Blueprint is built are not judged (%s%s): set what shows them and audit again."),
            Hidden.Num(), *FString::Join(Named, TEXT(", ")), Hidden.Num() > Named.Num() ? TEXT(", ...") : TEXT("")));
    }
    TInlineComponentArray<USceneComponent*> Components(Actor);
    for (const USceneComponent* Component : Components)
    {
        const USceneComponent* Parent = Component ? Component->GetAttachParent() : nullptr;
#if MCP_HAS_POSTPROCESS_ASKS_BODY
        // Who stands in the shape a post process works in is asked of its collision body. The editor's viewport gives it one all the same, so
        // the look was there and never in Play: it took a session an hour.
        const UPostProcessComponent* Look = Cast<UPostProcessComponent>(Component);
        const UPrimitiveComponent* Around = Cast<UPrimitiveComponent>(Parent);
        if (Look && !Look->bUnbound && Around && Around->GetCollisionEnabled() == ECollisionEnabled::NoCollision &&
            (Focus.Num() == 0 || Focus.Contains(Look->GetName()) || Focus.Contains(Around->GetName())))
        {
            OutNotes.Add(FString::Printf(TEXT("'%s' shows in the editor's viewport and never in Play: the engine asks the collision of '%s' who stands in it, "
                "and with NoCollision there is none. Give it CollisionEnabled QueryOnly (every channel may stay on Ignore), or the post process bUnbound."),
                *Look->GetName(), *Around->GetName()));
        }
#endif
        if (!Parent || !Focus.Contains(Component->GetName()) || Component->IsUsingAbsoluteScale())
        {
            continue;
        }
        // A trigger box of extent 70x70x40 under a base flattened to (1.6, 1.6, 0.1) was 112x112x4 in the world, and
        // its 40 cm offset 4 cm: the reply only said the plate beside it was buried.
        const FVector Inherited = Parent->GetComponentScale();
        if (Inherited.GetAbsMax() <= Inherited.GetAbsMin() * 1.05)
        {
            continue;
        }
        // The part to move it to is the actor's root when that one is unscaled; the name DefaultSceneRoot was
        // offered even where no such part existed.
        const USceneComponent* Root = Actor->GetRootComponent();
        const FVector RootScale = Root ? Root->GetComponentScale() : FVector::ZeroVector;
        const bool bRootUnscaled = Root && Root != Parent && RootScale.GetAbsMax() <= RootScale.GetAbsMin() * 1.05;
        OutNotes.Add(FString::Printf(
            TEXT("'%s' is attached to '%s', which is scaled unevenly (%g, %g, %g), so it takes that scale too: its "
                 "size and offsets are stretched the same way in the world. Attach it to an unscaled part%s to keep "
                 "its own size."),
            *Component->GetName(), *Parent->GetName(), Inherited.X, Inherited.Y, Inherited.Z,
            bRootUnscaled ? *FString::Printf(TEXT(" (%s)"), *Root->GetName()) : TEXT("")));
    }
}

int32 TellParts(const FPartAudit& Audit, TArray<TSharedPtr<FJsonValue>>& OutRows, TArray<FString>& OutWarnings)
{
    TArray<FString> Inside;
    int32 Found = 0;
    for (const FPartIssue& Issue : Audit.Issues)
    {
        if (Issue.IsSlight() || ++Found > MaxReported)
        {
            continue;
        }
        const TSharedPtr<FJsonObject> Row = IssueToJson(Issue);
        Row->RemoveField(TEXT("issue")); // the sentence says it
        OutRows.Add(MakeShared<FJsonValueObject>(Row));
        if (Issue.Other.IsEmpty())
        {
            OutWarnings.Add(Issue.Issue);
            continue;
        }
        Inside.Add(FString::Printf(TEXT("'%s' %.1f units into '%s' (%.0f%% of its surface)"), *Issue.Component, Issue.Depth, *Issue.Other, Issue.InsideShare * 100.0));
    }
    if (Inside.Num() > 0)
    {
        OutWarnings.Add(FString::Printf(TEXT("Parts that reach into another: %s%s. Move them out until they only touch, or tag them mcp.placement.ok if that is meant."),
                                        *FString::Join(Inside, TEXT(", ")), Found > MaxReported ? *FString::Printf(TEXT(", and %d more"), Found - MaxReported) : TEXT("")));
    }
    OutWarnings.Append(Audit.Notes);
    return Found;
}

int32 AppendPartWarnings(UBlueprint* Blueprint, const TSet<FString>& Focus, const TSharedPtr<FJsonObject>& Result)
{
    if (!Blueprint || !Result.IsValid())
    {
        return 0;
    }
    const FPartAudit Audit = AuditBlueprintParts(Blueprint, Focus, 0.5, true);
    TArray<TSharedPtr<FJsonValue>> Entries;
    TArray<FString> Warnings;
    const int32 Found = TellParts(Audit, Entries, Warnings);
    if (Entries.Num() > 0)
    {
        Result->SetArrayField(TEXT("partWarnings"), Entries);
    }
    for (const FString& Warning : Warnings)
    {
        McpHandlerUtils::AppendWarning(Result, Warning);
    }
    return Found;
}

int32 AppendPartWarnings(const FString& BlueprintPath, const TSet<FString>& Focus, const TSharedPtr<FJsonObject>& Result)
{
    FString Normalized;
    FString Error;
    return AppendPartWarnings(LoadBlueprintAsset(BlueprintPath, Normalized, Error), Focus, Result);
}

int32 AppendMeshUserWarnings(UStaticMesh* Mesh, const TSharedPtr<FJsonObject>& Result)
{
    if (!Mesh || !Result.IsValid())
    {
        return 0;
    }
    TArray<FName> Referencers;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetReferencers(
        Mesh->GetOutermost()->GetFName(), Referencers);
    Referencers.Sort(FNameLexicalLess());
    TArray<TSharedPtr<FJsonValue>> Entries;
    TArray<FString> Warnings;
    int32 Found = 0;
    int32 Audited = 0;
    // ponytail: loaded Blueprints only (no package is loaded to answer this), at most 8 of them; a Blueprint
    // that was never opened this session is checked by audit_placement blueprintPath. A warning names a Blueprint by
    // its short name, which the reply funnel cannot judge, so one the caller may not be told of is never read.
    for (const FName& Package : Referencers)
    {
        const FString PackageName = Package.ToString();
        UBlueprint* Blueprint = McpHandlerUtils::HeldPackage(PackageName) ? FindObject<UBlueprint>(
            nullptr, *McpToObjectPath(PackageName)) : nullptr;
        if (!Blueprint || Audited++ >= 8)
        {
            continue;
        }
        const FPartAudit Audit = AuditBlueprintPartsUsingMesh(Blueprint, Mesh);
        for (const FPartIssue& Issue : Audit.Issues)
        {
            if (!Issue.IsSlight() && Found++ < MaxReported)
            {
                TSharedPtr<FJsonObject> Entry = IssueToJson(Issue);
                Entry->SetStringField(TEXT("blueprintPath"), PackageName);
                Entries.Add(MakeShared<FJsonValueObject>(Entry));
                Warnings.Add(FString::Printf(TEXT("%s: %s"), *FPackageName::GetShortName(PackageName), *Issue.Issue));
            }
        }
    }
    if (Entries.Num() > 0)
    {
        Result->SetArrayField(TEXT("partWarnings"), Entries);
        for (const FString& Warning : Warnings)
        {
            McpHandlerUtils::AppendWarning(Result, Warning);
        }
    }
    return Found;
}

TSharedPtr<FJsonObject> BuildBlueprintAuditReply(const FString& BlueprintPath, double Tolerance, int32 Limit,
                                                 FString& OutError)
{
    FString Normalized;
    UBlueprint* Blueprint = LoadBlueprintAsset(BlueprintPath, Normalized, OutError);
    if (!Blueprint)
    {
        return nullptr;
    }
    const FPartAudit Audit = AuditBlueprintParts(Blueprint, TSet<FString>(), Tolerance);
    if (!Audit.Error.IsEmpty())
    {
        OutError = Audit.Error;
        return nullptr;
    }
    TMap<FString, int32> KindCounts;
    TArray<TSharedPtr<FJsonValue>> Problems;
    for (int32 Index = 0; Index < Audit.Issues.Num(); ++Index)
    {
        KindCounts.FindOrAdd(Audit.Issues[Index].Kind) += 1;
        if (Index < Limit)
        {
            TSharedPtr<FJsonObject> Entry = IssueToJson(Audit.Issues[Index]);
            Entry->SetNumberField(TEXT("severity"), McpRoundTo(Audit.Issues[Index].Depth, 10.0));
            Problems.Add(MakeShared<FJsonValueObject>(Entry));
        }
    }
    TSharedPtr<FJsonObject> Kinds = MakeShared<FJsonObject>();
    for (const TPair<FString, int32>& Pair : KindCounts)
    {
        Kinds->SetNumberField(Pair.Key, Pair.Value);
    }
    TSharedPtr<FJsonObject> Data = MakeShared<FJsonObject>();
    Data->SetStringField(TEXT("blueprintPath"), Normalized);
    Data->SetNumberField(TEXT("examined"), Audit.Examined);
    Data->SetNumberField(TEXT("flagged"), Audit.Issues.Num());
    Data->SetNumberField(TEXT("returned"), Problems.Num());
    Data->SetObjectField(TEXT("byKind"), Kinds);
    Data->SetArrayField(TEXT("problems"), Problems);
    if (Audit.bHasGround)
    {
        Data->SetNumberField(TEXT("groundZ"), McpRoundTo(Audit.GroundZ, 10.0));
    }
    TArray<TSharedPtr<FJsonValue>> Notes = McpHandlerUtils::ToJsonStringArray(Audit.Notes);
    if (Notes.Num() > 0)
    {
        Data->SetArrayField(TEXT("warnings"), Notes);
    }
    return Data;
}
} // namespace McpPartPlacement
