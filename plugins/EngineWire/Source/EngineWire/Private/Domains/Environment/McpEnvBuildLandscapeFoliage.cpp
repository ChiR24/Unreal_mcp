#include "Domains/Environment/McpEnvShared.h"
#include "Domains/Foliage/McpFoliagePrivate.h"
#include "Domains/Landscape/McpLandscapeShared.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Foundation/Reflection/McpPropertyReflection.h"

namespace McpEnvironmentHandlers {
namespace {

bool ConfigureLandscapeActor(const FString &LowerSub, FEnvironmentBuildContext &Context)
{
    FString Ambiguous;
    ALandscape *Landscape = McpLandscapeHandlers::McpFindLandscape(Context.Payload, &Ambiguous);
    if (!Landscape)
    {
        Context.bSuccess = false;
        Context.Message = Ambiguous.IsEmpty() ? FString::Printf(TEXT("Landscape not found for %s"), *LowerSub) : Ambiguous;
        Context.ErrorCode = Ambiguous.IsEmpty() ? TEXT("LANDSCAPE_NOT_FOUND") : TEXT("LANDSCAPE_AMBIGUOUS");
        return true;
    }

    // Only configure_landscape_lod lands here (configure_landscape_material goes to
    // HandleSetLandscapeMaterial). It used to report success with nothing applied or with
    // configurationErrors listed. Its writes recorded no undo and fired no edit event, so a World Partition
    // landscape's streaming proxies kept the old LOD and nothing redrew until a reload.
    FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Configure Landscape LOD")), EMcpMutationDurability::EditorStateOnly,
                                            TArray<UObject *>());
    Landscape->Modify();
    const int32 AppliedCount = McpApplyEnvironmentSettings(Landscape, Context.Payload, Context.Resp);
    const TArray<TSharedPtr<FJsonValue>> *Applied = nullptr;
    TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
    if (Context.Resp->TryGetArrayField(TEXT("configuredProperties"), Applied) && Applied)
    {
        for (const TSharedPtr<FJsonValue> &Name : *Applied)
        {
            FProperty *Property = Name.IsValid() ? FindFProperty<FProperty>(Landscape->GetClass(), FName(*Name->AsString())) : nullptr;
            if (!Property) continue;
            FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
            Landscape->PostEditChangeProperty(Event);
            Values->SetField(Property->GetName(), McpPropertyReflection::ExportWrittenValueToJson(Landscape, Property));
        }
    }
    Context.Resp->SetObjectField(TEXT("values"), Values);
    Transaction.DescribeInto(Context.Resp);
    const TArray<TSharedPtr<FJsonValue>> *Errors = nullptr;
    const bool bErrors = Context.Resp->TryGetArrayField(TEXT("configurationErrors"), Errors) && Errors && Errors->Num() > 0;
    Context.Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
    Context.Resp->SetStringField(TEXT("actorPath"), Landscape->GetPathName());
    if (bErrors || AppliedCount == 0)
    {
        Context.bSuccess = false;
        Context.Message = bErrors
            ? FString(TEXT("Some landscape settings could not be applied; see configurationErrors"))
            : FString(TEXT("No landscape setting applied: pass settings keyed by landscape property name, e.g. {\"LODDistributionSetting\": 1.5}"));
        Context.ErrorCode = bErrors ? TEXT("CONFIGURATION_FAILED") : TEXT("NO_SETTING_SUPPLIED");
        return true;
    }
    Landscape->MarkPackageDirty();
    McpHandlerUtils::AddVerification(Context.Resp, Landscape);
    Context.bSuccess = true;
    Context.Message = FString::Printf(TEXT("Landscape action completed: %s"), *LowerSub);
    Context.ErrorCode.Empty();
    return true;
}

}

bool HandleBuildLandscapeAndFoliageAction(const FString &LowerSub, FEnvironmentBuildContext &Context)
{
    FString Message;
    FString ErrorCode;

    if (LowerSub == TEXT("import_heightmap"))
    {
        const bool bResult = McpLandscapeHandlers::McpImportLandscapeHeightmap(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("export_heightmap"))
    {
        const bool bResult = McpLandscapeHandlers::McpExportLandscapeHeightmap(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("create_landscape_layer_info"))
    {
        const bool bResult = McpLandscapeHandlers::McpCreateLandscapeLayerInfo(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_landscape_splines"))
    {
        const bool bResult = McpLandscapeHandlers::McpConfigureLandscapeSplines(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("create_landscape_streaming_proxy"))
    {
        const bool bResult = McpLandscapeHandlers::McpCreateLandscapeStreamingProxy(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    if (LowerSub == TEXT("configure_landscape_lod"))
    {
        return ConfigureLandscapeActor(LowerSub, Context);
    }
    if (LowerSub == TEXT("configure_foliage_mesh") ||
        LowerSub == TEXT("configure_foliage_placement") ||
        LowerSub == TEXT("configure_foliage_lod") ||
        LowerSub == TEXT("configure_foliage_collision") ||
        LowerSub == TEXT("configure_foliage_culling"))
    {
        const bool bResult = McpFoliageHandlers::McpConfigureFoliageType(Context.Payload, Context.Resp, Message, ErrorCode);
        MarkActorConfigurationResult(Context, bResult, Message, ErrorCode);
        return true;
    }
    return false;
}

}
