// Copyright (c) 2025 EngineWire Contributors
//
// system_control audit_budgets (McpPerfBudgets.h): the loaded level judged against the project's budgets, one row per
// budget: the limit and where it came from (manifest, platform, default), what was measured, and within, over,
// not_budgeted (nothing sets it) or not_measured (the editor cannot read it now, and why), the verdicts rule set
// budgets gives (McpPerfBudgetJudge.cpp). Read only.

#include "Domains/Perception/McpPerception.h"
#include "Domains/Performance/Manifest/McpPerfBudgets.h"

#include "Algo/Find.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Framework/Docking/TabManager.h"
#include "RHI.h"
// The thread times: in RenderTimer.h where the engine has that header, in RenderCore.h before it.
#if __has_include("RenderTimer.h")
#include "RenderTimer.h"
#else
#include "RenderCore.h"
#endif
#include "Widgets/SWindow.h"

namespace McpPerfBudgets
{
namespace
{
const TCHAR* const Checks[] = {TEXT("frame_time"), TEXT("texture_memory"), TEXT("texture_size"), TEXT("texel_density"),
                               TEXT("triangles"), TEXT("nanite"), TEXT("shadow_lights"), TEXT("mesh_memory"), TEXT("audio_memory"),
                               TEXT("asset_memory"), TEXT("draw_calls"), TEXT("lumen"), TEXT("virtual_shadow_maps"),
                               TEXT("foliage_cull"), TEXT("foliage_instances")};

// The busiest thread of the last frame the editor drew: the frame cannot be shorter than it. The GPU counts only where
// the RHI times it (not with -nullrhi or GPU timing off), and a minimized editor draws nothing to time.
TSharedPtr<FJsonObject> AuditFrameTime(FBudgetRead& Read, const McpBudgetManifest::FResolved& Budgets)
{
    TSharedPtr<FJsonObject> Row = AuditRow(TEXT("frame_time"), TEXT("frameTimeMs"), TEXT("ms"), Budgets);
    const TSharedPtr<SWindow> Root = FGlobalTabmanager::Get()->GetRootWindow();
    if (Root.IsValid() && Root->IsWindowMinimized())
    {
        NotMeasured(Read, Row, TEXT("the editor window is minimized, so no frame is drawn; restore it (control_editor configure_editor setting window)"));
        return Row;
    }
    TSharedPtr<FJsonObject> Threads = MakeShared<FJsonObject>();
    const TPair<const TCHAR*, double> Times[] = {
        {TEXT("game"), FPlatformTime::ToMilliseconds(GGameThreadTime)},
        {TEXT("render"), FPlatformTime::ToMilliseconds(GRenderThreadTime)},
        {TEXT("rhi"), FPlatformTime::ToMilliseconds(GRHIThreadTime)},
        {TEXT("gpu"), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles())},
    };
    const TCHAR* Busiest = nullptr;
    double BusiestMs = 0.0;
    for (const TPair<const TCHAR*, double>& Time : Times)
    {
        if (Time.Value > 0.0)
        {
            Threads->SetNumberField(Time.Key, McpRoundTo(Time.Value, 100.0));
        }
        if (Time.Value > BusiestMs)
        {
            Busiest = Time.Key;
            BusiestMs = Time.Value;
        }
    }
    Row->SetObjectField(TEXT("threads"), Threads);
    if (!Busiest)
    {
        NotMeasured(Read, Row, TEXT("no thread time is recorded yet: the editor has drawn no frame"));
        return Row;
    }
    Row->SetStringField(TEXT("busiestThread"), Busiest);
    if (!Threads->HasField(TEXT("gpu")))
    {
        Row->SetStringField(TEXT("note"), TEXT("GPU time not recorded (no GPU timing on this RHI: -nullrhi, or enable_gpu_timing off): CPU threads only"));
    }
    Judge(Read, Row, BusiestMs);
    return Row;
}

TSharedPtr<FJsonObject> AuditTexelDensity(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets)
{
    TSharedPtr<FJsonObject> Row = AuditRow(TEXT("texel_density"), TEXT("texelsPerMetre"), TEXT("texels/m"), Budgets);
    TSet<const AActor*> Actors;
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            Actors.Add(*It);
        }
    }
    const McpPerception::FTexelReference Reference = McpPerception::TexelReferenceOf(Budgets);
    const TSharedPtr<FJsonObject> Texel = McpPerception::TexelDensity(Actors, Reference);
    Row->SetNumberField(TEXT("tolerance"), Reference.Tolerance);
    Row->SetObjectField(TEXT("detail"), Texel);
    double Median = 0.0, Outliers = 0.0;
    if (!Texel->TryGetNumberField(TEXT("medianTexelsPerMetre"), Median))
    {
        NotMeasured(Read, Row, Texel->GetStringField(TEXT("note")));
        return Row;
    }
    // The level's median density, and over when a slot is outside the tolerance of the target (without one, of that
    // median: the slots are still judged against each other, so the row is never only not_budgeted).
    Texel->TryGetNumberField(TEXT("outliers"), Outliers);
    Row->SetNumberField(TEXT("measured"), Median);
    Row->SetStringField(TEXT("measuredAs"), TEXT("the median texel density of the level's judged slots"));
    Row->SetNumberField(TEXT("outliers"), Outliers);
    Read.Fact(Row, TEXT("outliers"), int64(Outliers));
    return Row;
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld* World, const McpBudgetManifest::FResolved& Budgets, const TSet<FString>& Asked, FString& OutMessage,
                              FString& OutError)
{
    FBudgetRead Read;
    TMap<FString, TSharedPtr<FJsonObject>> Rows;
    const auto Has = [&Asked](const TCHAR* Check) { return Asked.Contains(Check); };
    TSharedPtr<FJsonObject> Memory, Size, Triangles, Nanite;
    if (Has(TEXT("frame_time")))
    {
        Rows.Add(TEXT("frame_time"), AuditFrameTime(Read, Budgets));
    }
    if (Has(TEXT("texture_memory")) || Has(TEXT("texture_size")) || Has(TEXT("asset_memory")))
    {
        AuditTextures(Read, World, Budgets, &Memory, Has(TEXT("texture_size")) ? &Size : nullptr);
        Rows.Add(TEXT("texture_memory"), Has(TEXT("texture_memory")) ? Memory : nullptr);
        Rows.Add(TEXT("texture_size"), Size);
    }
    if (Has(TEXT("mesh_memory")) || Has(TEXT("audio_memory")) || Has(TEXT("asset_memory")))
    {
        // Below 0 when texture_memory measured nothing (no texture built): asset_memory then says it counts no textures.
        double TextureMB = -1.0;
        if (Memory.IsValid() && !Memory->TryGetNumberField(TEXT("measured"), TextureMB))
        {
            TextureMB = -1.0;
        }
        TSharedPtr<FJsonObject> Mesh, Audio, Asset;
        AuditMemory(Read, World, Budgets, TextureMB, &Mesh, &Audio, Has(TEXT("asset_memory")) ? &Asset : nullptr);
        Rows.Add(TEXT("mesh_memory"), Has(TEXT("mesh_memory")) ? Mesh : nullptr);
        Rows.Add(TEXT("audio_memory"), Has(TEXT("audio_memory")) ? Audio : nullptr);
        Rows.Add(TEXT("asset_memory"), Asset);
    }
    if (Has(TEXT("draw_calls")))
    {
        Rows.Add(TEXT("draw_calls"), AuditDrawCalls(Read, World, Budgets));
    }
    if (Has(TEXT("lumen")) || Has(TEXT("virtual_shadow_maps")))
    {
        TSharedPtr<FJsonObject> Lumen, Vsm;
        AuditRenderFeatures(Read, Budgets, Has(TEXT("lumen")) ? &Lumen : nullptr, Has(TEXT("virtual_shadow_maps")) ? &Vsm : nullptr);
        Rows.Add(TEXT("lumen"), Lumen);
        Rows.Add(TEXT("virtual_shadow_maps"), Vsm);
    }
    if (Has(TEXT("texel_density")))
    {
        Rows.Add(TEXT("texel_density"), AuditTexelDensity(Read, World, Budgets));
    }
    if (Has(TEXT("triangles")) || Has(TEXT("nanite")))
    {
        AuditMeshes(Read, World, Budgets, Has(TEXT("triangles")) ? &Triangles : nullptr, Has(TEXT("nanite")) ? &Nanite : nullptr);
        Rows.Add(TEXT("triangles"), Triangles);
        Rows.Add(TEXT("nanite"), Nanite);
    }
    if (Has(TEXT("shadow_lights")))
    {
        Rows.Add(TEXT("shadow_lights"), AuditShadowLights(Read, World, Budgets));
    }
    if (Has(TEXT("foliage_cull")) || Has(TEXT("foliage_instances")))
    {
        TSharedPtr<FJsonObject> Cull, Instances;
        AuditFoliage(Read, World, Budgets, Cull, Instances);
        Rows.Add(TEXT("foliage_cull"), Cull);
        Rows.Add(TEXT("foliage_instances"), Instances);
    }
    // The rows in the checks' own order, judged, and a count of each verdict.
    TArray<TSharedPtr<FJsonObject>> Judged;
    for (const TCHAR* Check : Checks)
    {
        if (const TSharedPtr<FJsonObject>* Row = Rows.Find(Check); Row && Row->IsValid())
        {
            Judged.Add(*Row);
        }
    }
    if (!JudgeRows(Read, Judged, OutError))
    {
        return nullptr;
    }
    TArray<TSharedPtr<FJsonValue>> Out;
    TArray<FString> Over;
    TMap<FString, int32> Counts;
    for (const TSharedPtr<FJsonObject>& Row : Judged)
    {
        const FString Status = Row->GetStringField(TEXT("status"));
        ++Counts.FindOrAdd(Status);
        if (Status == TEXT("over"))
        {
            Over.Add(Row->GetStringField(TEXT("check")));
        }
        Out.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("checks"), Out);
    Result->SetStringField(TEXT("world"), World->GetPathName());
    if (!Budgets.Platform.IsEmpty())
    {
        Result->SetStringField(TEXT("platform"), Budgets.Platform);
    }
    Result->SetStringField(TEXT("manifest"), McpBudgetManifest::ProjectManifestPath());
    TSharedPtr<FJsonObject> Summary = MakeShared<FJsonObject>();
    for (const TCHAR* Status : {TEXT("within"), TEXT("over"), TEXT("not_measured"), TEXT("not_budgeted")})
    {
        Summary->SetNumberField(Status, Counts.FindRef(Status));
    }
    Result->SetObjectField(TEXT("summary"), Summary);
    if (World->IsPartitionedWorld())
    {
        McpHandlerUtils::AppendWarning(Result, TEXT("World Partition level: only the cells loaded now are counted."));
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    const FString Platform = Budgets.Platform.IsEmpty() ? FString() : FString::Printf(TEXT(" for %s"), *Budgets.Platform);
    OutMessage = Over.Num() > 0 ? FString::Printf(TEXT("%d of %d check(s) over budget%s: %s."), Over.Num(), Out.Num(), *Platform, *FString::Join(Over, TEXT(", ")))
                                : FString::Printf(TEXT("No check over budget%s (%d within, %d not measured, %d not budgeted)."), *Platform,
                                                  Counts.FindRef(TEXT("within")), Counts.FindRef(TEXT("not_measured")), Counts.FindRef(TEXT("not_budgeted")));
    return Result;
}

bool HandleAudit(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                 TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TSet<FString> Asked;
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("checks")))
    {
        const TCHAR* const* Known = Algo::FindByPredicate(Checks, [&Name](const TCHAR* Check) { return Name.Equals(Check, ESearchCase::IgnoreCase); });
        if (!Known)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("checks takes frame_time, texture_memory, texture_size, "
                "texel_density, triangles, nanite, shadow_lights, mesh_memory, audio_memory, asset_memory, draw_calls, lumen, "
                "virtual_shadow_maps, foliage_cull and foliage_instances; '%s' is none of them."), *Name), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Asked.Add(*Known);
    }
    if (Asked.Num() == 0)
    {
        for (const TCHAR* Check : Checks)
        {
            Asked.Add(Check);
        }
    }
    McpBudgetManifest::FResolved Budgets;
    FString Code, Message;
    if (!McpBudgetManifest::ResolveForRequest(Payload, Budgets, Code, Message))
    {
        Bridge.SendAutomationError(Socket, RequestId, Message, Code);
        return true;
    }
    // The editor's level, or the game while Play runs: the world a player would be in.
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is loaded to audit."), TEXT("NO_WORLD"));
        return true;
    }
    FString Error;
    const TSharedPtr<FJsonObject> Result = Audit(World, Budgets, Asked, Message, Error);
    if (!Result.IsValid())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result, FString());
    return true;
}
} // namespace McpPerfBudgets
