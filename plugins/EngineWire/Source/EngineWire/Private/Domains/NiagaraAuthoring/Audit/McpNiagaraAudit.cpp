// Copyright (c) 2025 EngineWire Contributors
//
// manage_effect audit_niagara (McpNiagaraAudit.h): scalability and GPU bounds per system, then data channels, read as
// facts and judged by rule set niagara.

#include "Domains/NiagaraAuthoring/Audit/McpNiagaraAudit.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "NiagaraEffectType.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"

namespace McpNiagaraAudit
{
namespace
{
constexpr int32 MaxSystems = 500;

// A member by name, as it moved between UNiagaraEmitter (5.0) and FVersionedNiagaraEmitterData (5.1+): an enum's
// value name or a bool's 0 or 1; empty when the type has no such member.
FString Member(const UStruct* Type, const void* Container, const TCHAR* Name)
{
    const FProperty* Property = Type ? Type->FindPropertyByName(Name) : nullptr;
    if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
    {
        return Enum->GetEnum()->GetNameStringByValue(Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Enum->ContainerPtrToValuePtr<void>(Container)));
    }
    if (const FByteProperty* Byte = CastField<FByteProperty>(Property); Byte && Byte->Enum)
    {
        return Byte->Enum->GetNameStringByValue(Byte->GetPropertyValue_InContainer(Container));
    }
    if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
    {
        return Bool->GetPropertyValue_InContainer(Container) ? TEXT("1") : TEXT("0");
    }
    return FString();
}

} // namespace

void ReadSystem(UNiagaraSystem& System, FRead& Read)
{
    using McpDatalog::FValue;
    const auto N = [](int64 V) { return FValue::Number(V); };
    const int32 S = Read.Systems.Add(System.GetPathName());
    const bool bSystemFixed = Member(UNiagaraSystem::StaticClass(), &System, TEXT("bFixedBounds")) == TEXT("1");
    Read.Facts.Add(TEXT("system"), {N(S), FValue::Bool(System.GetEffectType() != nullptr), FValue::Bool(bSystemFixed)});
    // A fixed box as the engine makes it, a 2 m cube about the system: nobody sized it to the effect (-1: the system's).
    const auto Unsized = [](const FBox& Box) { return Box.Min.Equals(FVector(-100.0)) && Box.Max.Equals(FVector(100.0)); };
    const FStructProperty* SystemBox = FindFProperty<FStructProperty>(UNiagaraSystem::StaticClass(), TEXT("FixedBounds"));
    if (SystemBox && SystemBox->Struct->GetFName() == NAME_Box && Unsized(*SystemBox->ContainerPtrToValuePtr<FBox>(&System)))
    {
        Read.Facts.Add(TEXT("default_box"), {N(S), N(-1)});
    }
    if (System.GetEffectType())
    {
        const FNiagaraSystemScalabilitySettings& Settings = System.GetScalabilitySettings();
        Read.Facts.Add(TEXT("scalability"), {N(S), FValue::Bool(Settings.bCullByDistance), FValue::Float(Settings.MaxDistance), FValue::Bool(Settings.bCullMaxInstanceCount),
                                             N(Settings.MaxInstances), FValue::Bool(Settings.bCullPerSystemMaxInstanceCount), N(Settings.MaxSystemInstances)});
    }
    TArray<FNiagaraEmitterHandle>& Handles = MCP_MUTABLE_EMITTER_HANDLES(&System);
    for (int32 E = 0; E < Handles.Num(); ++E)
    {
        const MCP_NIAGARA_EMITTER_DATA_TYPE* Data = MCP_GET_EMITTER_DATA(Handles[E]);
        if (!Handles[E].GetIsEnabled() || !Data)
        {
            continue;
        }
        const UStruct* Type = MCP_NIAGARA_EMITTER_DATA_STRUCT();
        const FString Bounds = Member(Type, Data, TEXT("CalculateBoundsMode"));
        Read.Facts.Add(TEXT("emitter"), {N(S), N(E), FValue::Bool(Data->SimTarget == ENiagaraSimTarget::GPUComputeSim), FValue::Symbol(Bounds),
                                         FValue::Bool(Member(Type, Data, TEXT("bFixedBounds")) == TEXT("1"))});
        if (Unsized(Data->FixedBounds)) Read.Facts.Add(TEXT("default_box"), {N(S), N(E)});
        Read.Emitters.Add({S, E}, {Handles[E].GetName().ToString(), Bounds});
    }
}

TArray<FFinding> Judge(const FRead& Read, FString* OutError)
{
    TArray<FFinding> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("niagara"), Read.Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        const int32 I = int32(Row[1].Int);
        const FString& Kind = Row[3].Text;
        if (Kind == TEXT("no_effect_type"))
        {
            Out.Add({TEXT("scalability"), Kind, Read.Systems[I], TEXT("no effect type: no scalability rules cull it by distance, cap its instances or lower its detail")});
        }
        else if (Kind == TEXT("no_distance_cull"))
        {
            Out.Add({TEXT("scalability"), Kind, Read.Systems[I], TEXT("its scalability settings for this platform never cull it by distance: it simulates however far away it plays")});
        }
        else if (Kind == TEXT("no_instance_cap"))
        {
            Out.Add({TEXT("scalability"), Kind, Read.Systems[I], TEXT("its scalability settings for this platform cap neither its instances nor its effect type's"), false});
        }
        else if (Kind == TEXT("gpu_dynamic_bounds"))
        {
            const TPair<FString, FString>& Emitter = Read.Emitters.FindChecked({I, int32(Row[2].Int) - 1});
            Out.Add({TEXT("gpu_bounds"), Kind, Read.Systems[I], FString::Printf(TEXT("emitter %s simulates on the GPU with %s bounds: the CPU cannot read its particles back, so it is culled by a box that does not follow them; give the system or emitter fixed bounds"),
                     *Emitter.Key, Emitter.Value.IsEmpty() ? TEXT("dynamic") : *Emitter.Value.ToLower())});
        }
        else if (Kind == TEXT("gpu_bounds_unsized"))
        {
            const TPair<FString, FString>& Emitter = Read.Emitters.FindChecked({I, int32(Row[2].Int) - 1});
            Out.Add({TEXT("gpu_bounds"), Kind, Read.Systems[I], FString::Printf(TEXT("emitter %s simulates on the GPU and is culled by a fixed box nobody sized, the engine's 2 m cube about the system: the effect vanishes once that cube leaves the view, however far its particles reach; give the box the extent they fill (bounds)"), *Emitter.Key)});
        }
        else
        {
            Out.Add(ChannelFinding(Read, Kind, I));
        }
    }
    return Out;
}

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    // Through the shared path check, as every other folder read: the folder was used as sent, and "/Game/FX/" (its
    // trailing slash kept) matched no folder and answered sound over 0 systems.
    const FString Raw = GetJsonStringField(Payload, TEXT("path"));
    FString Root = SanitizeProjectRelativePath(Raw.IsEmpty() ? FString(TEXT("/Game")) : Raw);
    while (Root.Len() > 1 && Root.EndsWith(TEXT("/")))
    {
        Root.LeftChopInline(1);
    }
    if (Root.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, McpPathRefusalMessage(TEXT("path"), Raw), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    FARFilter Filter;
    Filter.PackagePaths.Add(FName(*Root));
    Filter.bRecursivePaths = true;
    MCP_AR_FILTER_ADD_CLASS(Filter, UNiagaraSystem::StaticClass());
    TArray<FAssetData> Assets;
    FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get().GetAssets(Filter, Assets);
    // A path-restricted caller audits only the systems in its own folders.
    Assets.RemoveAll([](const FAssetData& Asset) { return !McpCapabilityPrincipal::ActiveRequestPermitsPath(Asset.PackageName.ToString()); });
    TArray<UNiagaraSystem*> Systems;
    FRead Read;
    Read.Root = Root;
    for (int32 Index = 0; Index < Assets.Num() && Index < MaxSystems; ++Index)
    {
        if (UNiagaraSystem* System = Cast<UNiagaraSystem>(Assets[Index].GetAsset()))
        {
            Systems.Add(System);
            ReadSystem(*System, Read);
        }
    }
    TArray<TSharedPtr<FJsonValue>> Channels;
    ReadChannels(Systems, Read, Channels);
    FString Error;
    const TArray<FFinding> Findings = Judge(Read, &Error);
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const FFinding& Finding : Findings)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("check"), Finding.Check);
        Row->SetStringField(TEXT("kind"), Finding.Kind);
        Row->SetStringField(TEXT("subject"), Finding.Subject);
        Row->SetStringField(TEXT("detail"), Finding.Detail);
        Row->SetBoolField(TEXT("defect"), Finding.bDefect);
        Defects += Finding.bDefect ? 1 : 0;
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // Nothing read is not a sound folder: empty says the folder held no system and no data channel.
    const bool bEmpty = Systems.Num() == 0 && Channels.Num() == 0;
    Result->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : bEmpty ? TEXT("empty") : TEXT("sound"));
    Result->SetStringField(TEXT("path"), Root);
    Result->SetArrayField(TEXT("findings"), Rows);
    Result->SetNumberField(TEXT("defects"), Defects);
    Result->SetNumberField(TEXT("systems"), Systems.Num());
    Result->SetArrayField(TEXT("dataChannels"), Channels);
    Result->SetBoolField(TEXT("truncated"), Assets.Num() > MaxSystems);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d issue(s) and %d note(s) over %d Niagara system(s) and %d data channel(s)."),
        Defects, Findings.Num() - Defects, Systems.Num(), Channels.Num()), Result, FString());
    return true;
}
} // namespace McpNiagaraAudit
