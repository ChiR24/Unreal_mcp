// Copyright (c) 2025 EngineWire Contributors
//
// inspect audit_materials (McpPerception.h): the level viewport read as analyze_view reads it, then the checks asked:
// pbr (McpPerceptionPbr: base colour, metallic and roughness as the G-buffer holds them, per actor in view),
// texel_density (against the project's budget manifest, else the view's median), instancing (McpPerceptionTexel) and
// asset_ranges (the materials under path judged from the assets, McpPerceptionAssetRanges), looks (the looks kept
// for the level judged again, McpLookRegressions) and unlit (what in the whole level no light shades, McpPerceptionLight).
// The camera moves only when location or rotation is given.

#include "Domains/Perception/McpPerception.h"

#include "Algo/Find.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/View/McpInspectViewIds.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Misc/PackageName.h"
#include "EngineWireSubsystem.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Foundation/Viewport/McpScreenshotResample.h"

namespace McpPerception
{
namespace
{
const TCHAR* const AuditChecks[] = {TEXT("pbr"), TEXT("texel_density"), TEXT("instancing"), TEXT("asset_ranges"), TEXT("looks"), TEXT("unlit")};

int32 AuditCount(const TSharedPtr<FJsonObject>& Part, const TCHAR* Field)
{
    double Value = 0.0;
    return Part.IsValid() && Part->TryGetNumberField(Field, Value) ? int32(Value) : 0;
}
} // namespace

bool HandleAuditMaterials(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TSet<FString> Checks;
    for (const FString& Asked : McpHandlerUtils::GetStringArrayField(Payload, TEXT("checks")))
    {
        const TCHAR* const* Known = Algo::FindByPredicate(AuditChecks, [&Asked](const TCHAR* Name) { return Asked.Equals(Name, ESearchCase::IgnoreCase); });
        if (!Known)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("checks takes pbr, texel_density, instancing, asset_ranges, looks and unlit; '%s' is "
                "none of them."), *Asked), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Checks.Add(*Known);
    }
    FString Folder = GetJsonStringField(Payload, TEXT("path"));
    Folder.RemoveFromEnd(TEXT("/"));
    // A content folder (it becomes an FName the registry filters on), one the caller may read.
    FText NotAPath;
    if (!Folder.IsEmpty() && (!FPackageName::IsValidLongPackageName(Folder, true, &NotAPath) || !McpCapabilityPrincipal::ActiveRequestPermitsPath(Folder)))
    {
        Bridge.SendAutomationError(Socket, RequestId, NotAPath.IsEmpty() ? FString::Printf(TEXT("path %s is outside the caller's allowed paths."), *Folder)
            : FString::Printf(TEXT("path '%s' is no content folder (such as /Game/Materials): %s"), *Folder, *NotAPath.ToString()),
            NotAPath.IsEmpty() ? TEXT("PATH_NOT_PERMITTED") : TEXT("INVALID_ARGUMENT"));
        return true;
    }
    if (Checks.Num() == 0)
    {
        Checks = {TEXT("pbr"), TEXT("texel_density"), TEXT("instancing")};
        if (!Folder.IsEmpty())
        {
            Checks.Add(TEXT("asset_ranges")); // a folder asks for the assets themselves too
        }
    }
    if (Checks.Contains(TEXT("asset_ranges")) && Folder.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("asset_ranges judges the materials under path: give the folder (such as /Game/Materials)."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    // Texel density is judged against the project's budgets: a manifest that does not read judges nothing.
    McpBudgetManifest::FResolved Budgets;
    if (Checks.Contains(TEXT("texel_density")))
    {
        FString Code, Message;
        if (!McpBudgetManifest::ResolveForRequest(Payload, Budgets, Code, Message))
        {
            Bridge.SendAutomationError(Socket, RequestId, Message, Code);
            return true;
        }
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    TArray<FString> Said;
    if (Checks.Contains(TEXT("pbr")) || Checks.Contains(TEXT("texel_density")))
    {
        McpInspectHandlers::FMcpViewCapture View;
        FString Error, Code;
        if (!McpInspectHandlers::McpCaptureView(Payload, TEXT("audit_materials"), true, View, Error, Code))
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, Code);
            return true;
        }
        const FFrame Frame = BuildFrame(View);
        if (Checks.Contains(TEXT("pbr")))
        {
            const TSharedPtr<FJsonObject> Pbr = PbrAsRendered(*View.Client, Frame, Error);
            if (!Pbr.IsValid())
            {
                Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
                return true;
            }
            Result->SetObjectField(TEXT("pbr"), Pbr);
            Said.Add(FString::Printf(TEXT("%d of %d actor(s) in view off physically based ranges"), AuditCount(Pbr, TEXT("flagged")), AuditCount(Pbr, TEXT("judged"))));
        }
        if (Checks.Contains(TEXT("texel_density")))
        {
            TSet<const AActor*> InView;
            for (const AActor* Actor : Frame.Actor)
            {
                InView.Add(Actor);
            }
            const FTexelReference Reference = TexelReferenceOf(Budgets);
            const TSharedPtr<FJsonObject> Texel = TexelDensity(InView, Reference);
            Result->SetObjectField(TEXT("texelDensity"), Texel);
            Said.Add(FString::Printf(TEXT("%d of %d material slot(s) %gx off %s"), AuditCount(Texel, TEXT("outliers")), AuditCount(Texel, TEXT("slots")),
                                     Reference.Tolerance, Reference.TargetPerMetre > 0.0 ? *FString::Printf(TEXT("the project's %g texels a metre"), Reference.TargetPerMetre)
                                                                                         : TEXT("the view's texel density")));
        }
        Result->SetObjectField(TEXT("cameraLocation"), McpHandlerUtils::VectorToJson(View.Client->GetViewLocation()));
        Result->SetObjectField(TEXT("cameraRotation"), McpHandlerUtils::RotatorToJson(View.Client->GetViewRotation()));
    }
    if (Checks.Contains(TEXT("asset_ranges")))
    {
        FString Error;
        const TSharedPtr<FJsonObject> Ranges = AssetRanges(Folder, Error);
        if (!Ranges.IsValid())
        {
            Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
            return true;
        }
        Result->SetObjectField(TEXT("assetRanges"), Ranges);
        Said.Add(FString::Printf(TEXT("%d of %d material asset(s) off physically based ranges"), AuditCount(Ranges, TEXT("flagged")), AuditCount(Ranges, TEXT("judged"))));
    }
    UWorld* const World = McpHandlerUtils::GetEditorWorld();
    if (!World && (Checks.Contains(TEXT("instancing")) || Checks.Contains(TEXT("unlit"))))
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No editor world available"), TEXT("NO_WORLD"));
        return true;
    }
    if (Checks.Contains(TEXT("unlit")))
    {
        const TSharedPtr<FJsonObject> Unlit = UnlitInLevel(*World);
        Result->SetObjectField(TEXT("unlit"), Unlit);
        Said.Add(FString::Printf(TEXT("%d actor(s) of the level with unlit materials"), AuditCount(Unlit, TEXT("actorCount"))));
    }
    if (Checks.Contains(TEXT("instancing")))
    {
        const TSharedPtr<FJsonObject> Instancing = InstancingGroups(World);
        Result->SetObjectField(TEXT("instancing"), Instancing);
        const TArray<TSharedPtr<FJsonValue>>* Groups = nullptr;
        Said.Add(FString::Printf(TEXT("%d group(s) of repeated meshes to instance"), Instancing->TryGetArrayField(TEXT("groups"), Groups) ? Groups->Num() : 0));
    }
    if (Checks.Contains(TEXT("looks")))
    {
        // Visual regressions: each look kept for this level drawn again and judged with FLIP, so a material change that
        // alters what a player sees is caught where it shows.
        TArray<McpLook::FKeptVerdict> Changed;
        Result->SetObjectField(TEXT("looks"), McpLook::KeptLooksBlock(McpHandlerUtils::GetEditorWorld(), Payload, Changed));
        Said.Add(FString::Printf(TEXT("%d kept look(s) changed%s"), Changed.Num(), Changed.Num() > 0 ? *(TEXT(", first '") + Changed[0].Name + TEXT("'")) : TEXT("")));
    }
    // Until a material's shaders finish compiling it draws as the engine's stand-in, and its buffers read the stand-in's.
    McpWarnFrameStillBuilding(Result);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Join(Said, TEXT("; ")) + TEXT("."), Result, FString());
    return true;
}
} // namespace McpPerception
