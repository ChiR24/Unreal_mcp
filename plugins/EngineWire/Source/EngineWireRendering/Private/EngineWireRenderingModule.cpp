// Copyright (c) 2025 EngineWire Contributors
//
// The Rendering domain pack: the sparse volume actions (verify_sparse_volume, make_sparse_volume) and the vertex
// animation texture actions (verify_vertex_animation, make_vertex_animation) it adds to manage_effect, and the upscaler
// actions (verify_upscaler, configure_upscaler) it adds to build_environment. EngineWire's StartupModule loads this
// module. The rendering compilers live here too, under Private/Domains as they were laid out in core: lighting
// moods, volumetric lighting, toon looks and glass caustics (build_environment), game juice (manage_effect), and the finish
// that keeps a model in plain colours from looking like clay (manage_asset).

#include "Core/Routing/McpConsolidatedActionRouting.h"
#include "Domains/Effect/McpEffectPrivate.h"
#include "Domains/Finish/McpFinish.h"
#include "Domains/Lighting/Mood/McpLightingMood.h"
#include "Domains/Lighting/Volumetric/McpVolumetricLighting.h"
#include "Domains/Toon/McpToonLook.h"
#include "Domains/Glass/McpGlass.h"
#include "Domains/LookDev/McpLookDev.h"
#include "Upscale/McpUpscale.h"
#include "Vat/McpVat.h"
#include "Volume/McpVolume.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

namespace
{
// compile_juice, audit_juice, measure_juice: the Juice handlers take the effect domain's context, as core's did.
bool HandleJuice(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	const FString SubAction = McpConsolidatedActions::GetPayloadSubAction(Payload);
	const McpEffectHandlers::FEffectActionContext Context{Bridge, RequestId, SubAction, Payload, Socket};
	return McpEffectHandlers::HandleJuice(Context);
}
} // namespace

class FEngineWireRenderingModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Assets.Register();
		Effect.Register();
		Environment.Register();
	}
	virtual void ShutdownModule() override
	{
		Environment.Unregister();
		Effect.Unregister();
		Assets.Unregister();
	}

private:
	FMcpActionPack Assets{TEXT("manage_asset"), {
		{TEXT("finish_model"), &McpFinish::HandleFinishModel, {}},
	}};
	FMcpActionPack Effect{TEXT("manage_effect"), {
		{TEXT("verify_sparse_volume"), &McpVolume::HandleVerifySparseVolume, {}},
		{TEXT("make_sparse_volume"), &McpVolume::HandleMakeSparseVolume, {}},
		{TEXT("verify_vertex_animation"), &McpVat::HandleVerifyVertexAnimation, {}},
		{TEXT("make_vertex_animation"), &McpVat::HandleMakeVertexAnimation, {}},
		{TEXT("compile_juice"), &HandleJuice, {}},
		{TEXT("audit_juice"), &HandleJuice, {}},
		{TEXT("measure_juice"), &HandleJuice, {}},
	}};
	FMcpActionPack Environment{TEXT("build_environment"), {
		{TEXT("verify_upscaler"), &McpUpscale::HandleVerifyUpscaler, {}},
		{TEXT("configure_upscaler"), &McpUpscale::HandleConfigureUpscaler, {}},
		{TEXT("compile_lighting_mood"), &McpLightingHandlers::HandleLightingMood, {}},
		{TEXT("audit_lighting_mood"), &McpLightingHandlers::HandleLightingMood, {}},
		{TEXT("compile_volumetric_lighting"), &McpLightingHandlers::HandleVolumetricLighting, {}},
		{TEXT("audit_volumetric_lighting"), &McpLightingHandlers::HandleVolumetricLighting, {}},
		{TEXT("compile_toon_look"), &McpToonHandlers::HandleToonLook, {}},
		{TEXT("audit_toon_look"), &McpToonHandlers::HandleToonLook, {}},
		{TEXT("compile_glass"), &McpGlassHandlers::HandleGlass, {}},
		{TEXT("audit_glass"), &McpGlassHandlers::HandleGlass, {}},
		{TEXT("compile_measured_material"), &McpLookDevHandlers::HandleLookDev, {}},
		{TEXT("audit_measured_material"), &McpLookDevHandlers::HandleLookDev, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireRenderingModule, EngineWireRendering)
