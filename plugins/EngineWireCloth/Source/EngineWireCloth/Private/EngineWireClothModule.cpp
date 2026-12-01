// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to ChaosClothAsset and ChaosCloth (EngineWireCloth.Build.cs says why it is a plugin of its own):
// Chaos Cloth assets (animation_physics verify_cloth_asset, make_cloth_asset) and Dataflow cloth (verify_cloth_dataflow,
// make_cloth_dataflow). EngineWirePhysics keeps these actions' entries and refuses them while this plugin is off; once it
// is on, they come here.

#include "Cloth/McpCloth.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireClothModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_cloth_asset"), &McpCloth::HandleVerifyClothAsset, {TEXT("ChaosClothAsset")}},
		{TEXT("make_cloth_asset"), &McpCloth::HandleMakeClothAsset, {TEXT("ChaosClothAsset")}},
#if MCP_HAS_CLOTH_DATAFLOW
		{TEXT("verify_cloth_dataflow"), &McpCloth::HandleVerifyClothDataflow, {TEXT("ChaosClothAsset"), TEXT("ChaosClothAssetDataflowNodes")}},
		{TEXT("make_cloth_dataflow"), &McpCloth::HandleMakeClothDataflow, {TEXT("ChaosClothAsset"), TEXT("ChaosClothAssetDataflowNodes")}},
#else
		// Built without Dataflow cloth: the handlers say why (this engine's Dataflow lacks the API), where a plugin check
		// would name a plugin some engines do not have (before 5.8 the nodes are a module of ChaosClothAssetEditor).
		{TEXT("verify_cloth_dataflow"), &McpCloth::HandleVerifyClothDataflow, {}},
		{TEXT("make_cloth_dataflow"), &McpCloth::HandleMakeClothDataflow, {}},
#endif
	}};
};

IMPLEMENT_MODULE(FEngineWireClothModule, EngineWireCloth)
