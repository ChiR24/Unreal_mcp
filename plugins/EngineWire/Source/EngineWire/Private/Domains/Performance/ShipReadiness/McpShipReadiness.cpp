// Copyright (c) 2025 EngineWire Contributors
//
// system_control audit_ship_readiness (McpShipReadiness.h): the readers' facts judged by rule set ship_readiness, and
// each platform's findings rendered with what they name and the fix, blockers first.

#include "Domains/Performance/ShipReadiness/McpShipReadiness.h"

#include "Algo/Find.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

namespace McpShipReadiness
{
namespace
{
// The W3C WebGPU default limits and the stores' requirements the rules judge against.
constexpr int64 PlayTargetSdk = 36;                   // Google Play, for new apps and updates since 31 August 2026
constexpr int64 WebGpuTexture = 8192;                 // maxTextureDimension2D
constexpr int64 WebGpuTextures = 16;                  // maxSampledTexturesPerShaderStage
constexpr int64 WebGpuBuffer = 256ll * 1024 * 1024;   // maxBufferSize

FString Sentence(const FString& Platform, const FString& Check, int64 K, const FShipRead& Read, int64 Limit)
{
    const auto Value = [&Read](const TCHAR* Key) { return Read.Settings.FindRef(Key); };
    if (Check == TEXT("package_name_default")) return FString::Printf(TEXT("The Android package name is the template's '%s': Google Play takes one package name per app. Set Project Settings > Android > Android Package Name."), *Value(TEXT("android.PackageName")));
    if (Check == TEXT("target_sdk_low")) return FString::Printf(TEXT("The Android build targets API level %s; Google Play takes only apps targeting %lld or higher. Raise Target SDK Version."), *Value(TEXT("android.TargetSDKVersion")), PlayTargetSdk);
    if (Check == TEXT("target_sdk_unset")) return FString::Printf(TEXT("No Target SDK Version is set for Android; Google Play takes only apps targeting %lld or higher."), PlayTargetSdk);
    if (Check == TEXT("no_arm64")) return TEXT("The Android build does not build for arm64: Google Play takes only apps with 64-bit native code. Turn on Support arm64.");
    if (Check == TEXT("bundle_id_default")) return FString::Printf(TEXT("The iOS bundle identifier is the template's '%s': the App Store needs the app's own. Set Project Settings > iOS > Bundle Identifier."), *Value(TEXT("ios.BundleIdentifier")));
    if (Check == TEXT("texture_too_large")) return FString::Printf(TEXT("%s cooks to %d px on a side, over the %lld every device takes: cap its Maximum Texture Size or its LOD group."), *Read.Textures[K], Read.TextureSides.FindRef(Platform)[K], Limit);
    if (Check == TEXT("nanite_fallback")) return FString::Printf(TEXT("%s draws with Nanite, which the mobile renderer does not: mobile draws its fallback mesh, so check the fallback's triangle count and look."), *Read.Meshes[K]);
    if (Check == TEXT("action_no_gamepad")) return FString::Printf(TEXT("%s has no gamepad key in any mapping context: console certification needs every action on the controller."), *Read.Actions[K]);
    if (Check == TEXT("texture_streaming_off")) return TEXT("Texture streaming is off (r.TextureStreaming 0): every mip of every texture stays resident in a console's fixed memory.");
    if (Check == TEXT("io_store_off")) return TEXT("Packaging does not use IoStore: console builds load from IoStore containers. Turn on Use Io Store in Project Settings > Packaging.");
    if (Check == TEXT("openxr_off")) return TEXT("The OpenXR plugin is not enabled: no headset runtime can drive the game. Enable OpenXR.");
    if (Check == TEXT("instanced_stereo_off")) return TEXT("Instanced stereo is off (vr.InstancedStereo): each eye is drawn in its own pass, doubling the draw calls.");
    if (Check == TEXT("mobile_multiview_off")) return TEXT("Mobile multi-view is off for Android (vr.MobileMultiView): a standalone headset draws each eye apart.");
    if (Check == TEXT("deferred_shading")) return TEXT("The project renders deferred (r.ForwardShading 0): MSAA, the anti-aliasing a headset needs, takes the forward renderer.");
    if (Check == TEXT("lumen_in_stereo")) return TEXT("Lumen lights the scene (r.DynamicGlobalIlluminationMethod 1): twice over at a headset's 72 to 120 Hz it rarely fits the frame.");
    if (Check == TEXT("material_textures")) return FString::Printf(TEXT("%s samples %d textures, over WebGPU's %lld per shader stage (maxSampledTexturesPerShaderStage)."), *Read.Materials[K], Read.MaterialTextures[K], WebGpuTextures);
    if (Check == TEXT("buffer_too_large")) return FString::Printf(TEXT("%s has a %.1f MiB buffer at its first LOD, over WebGPU's %lld MiB (maxBufferSize): split it."), *Read.Meshes[K], Read.MeshBytes[K] / 1048576.0, WebGpuBuffer / 1048576);
    if (Check == TEXT("nanite_atomics")) return FString::Printf(TEXT("%s draws with Nanite, whose rasterizer needs 64-bit atomics, which WebGPU's core features lack: give it a non-Nanite mesh for the web."), *Read.Meshes[K]);
    if (Check == TEXT("level_left_out")) return Read.Levels[K];
    // A check the rule set gained without a sentence here is still named, never told as another's.
    return FString::Printf(TEXT("The rule set's '%s' check flagged this for %s."), *Check, *Platform);
}
} // namespace

TSharedPtr<FJsonObject> Audit(UWorld* World, const TArray<FString>& Asked, FString& OutMessage, FString& OutError)
{
    FShipRead Read;
    for (const FString& Platform : Asked)
    {
        Read.Facts.Add(TEXT("target"), {McpDatalog::FValue::Symbol(Platform)});
    }
    for (const TPair<const TCHAR*, int64> Setting : {TPair<const TCHAR*, int64>(TEXT("play_target_sdk"), PlayTargetSdk), {TEXT("webgpu_texture"), WebGpuTexture},
             {TEXT("webgpu_textures"), WebGpuTextures}, {TEXT("webgpu_buffer"), WebGpuBuffer}})
    {
        Read.Facts.Add(TEXT("setting"), {McpDatalog::FValue::Symbol(Setting.Key), McpDatalog::FValue::Number(Setting.Value)});
    }
    ReadSettings(Read);
    ReadInput(Read);
    ReadLevels(Read);
    ReadContent(World, Read);
    McpDatalog::FEngine Rules;
    if (!McpRuleSets::Run(TEXT("ship_readiness"), Read.Facts, Rules, OutError))
    {
        return nullptr;
    }
    TMap<FString, int64> Limits;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("texture_limit")))
    {
        Limits.Add(Row[0].Text, Row[1].Int);
    }
    TMap<FString, TArray<TSharedPtr<FJsonValue>>> Findings;
    TMap<FString, TPair<int32, int32>> Counts;
    for (const TCHAR* Severity : {TEXT("blocker"), TEXT("warning")})
    {
        for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
        {
            if (Row[2].Text != Severity)
            {
                continue;
            }
            TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("check"), Row[1].Text);
            Entry->SetStringField(TEXT("severity"), Severity);
            Entry->SetStringField(TEXT("issue"), Sentence(Row[0].Text, Row[1].Text, Row[3].Int, Read, Limits.FindRef(Row[0].Text)));
            Findings.FindOrAdd(Row[0].Text).Add(MakeShared<FJsonValueObject>(Entry));
            (FCString::Strcmp(Severity, TEXT("blocker")) == 0 ? Counts.FindOrAdd(Row[0].Text).Key : Counts.FindOrAdd(Row[0].Text).Value) += 1;
        }
    }
    TMap<FString, FString> Status;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("status")))
    {
        Status.Add(Row[0].Text, Row[1].Text);
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    TArray<FString> Ready, NotReady;
    for (const FString& Platform : Asked)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("platform"), Platform);
        Row->SetStringField(TEXT("status"), Status.FindRef(Platform));
        Row->SetNumberField(TEXT("blockers"), Counts.FindRef(Platform).Key);
        Row->SetNumberField(TEXT("warnings"), Counts.FindRef(Platform).Value);
        Row->SetArrayField(TEXT("findings"), Findings.FindRef(Platform));
        if (Platform == TEXT("webgpu"))
        {
            Row->SetStringField(TEXT("basis"), TEXT("This engine has no WebGPU RHI, so nothing was drawn through WebGPU: the level is judged against the W3C WebGPU default limits and core features."));
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
        (Status.FindRef(Platform) == TEXT("not_ready") ? NotReady : Ready).Add(Platform);
    }
    TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
    Out->SetArrayField(TEXT("platforms"), Rows);
    Out->SetStringField(TEXT("world"), World->GetName());
    OutMessage = NotReady.Num() > 0 ? FString::Printf(TEXT("Not ready for %s; %s."), *FString::Join(NotReady, TEXT(", ")),
                                                      Ready.Num() > 0 ? *(TEXT("ready for ") + FString::Join(Ready, TEXT(", "))) : TEXT("ready for none"))
                                    : FString::Printf(TEXT("Ready for %s."), *FString::Join(Ready, TEXT(", ")));
    return Out;
}

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TArray<FString> Asked;
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("platforms")))
    {
        const TCHAR* const* Known = Algo::FindByPredicate(Platforms, [&Name](const TCHAR* Platform) { return Name.Equals(Platform, ESearchCase::IgnoreCase); });
        if (!Known)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("platforms takes mobile, console, xr and webgpu; '%s' is none of them."), *Name), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Asked.AddUnique(*Known);
    }
    if (Asked.Num() == 0)
    {
        for (const TCHAR* Platform : Platforms) Asked.Add(Platform);
    }
    UWorld* World = McpHandlerUtils::GetPlayOrEditorWorld();
    if (!World)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("No level is loaded to audit."), TEXT("NO_WORLD"));
        return true;
    }
    FString Message, Error;
    const TSharedPtr<FJsonObject> Result = Audit(World, Asked, Message, Error);
    if (!Result.IsValid())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    Bridge.SendAutomationResponse(Socket, RequestId, true, Message, Result, FString());
    return true;
}
} // namespace McpShipReadiness
