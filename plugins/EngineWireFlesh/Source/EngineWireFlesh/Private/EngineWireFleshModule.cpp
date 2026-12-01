// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to ChaosFlesh and TetMeshing (EngineWireFlesh.Build.cs says why it is a plugin of its own): Chaos Flesh assets (animation_physics verify_flesh_asset, make_flesh_asset).
// EngineWirePhysics keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "Flesh/McpFlesh.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireFleshModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_flesh_asset"), &McpFlesh::HandleVerifyFleshAsset, {TEXT("ChaosFlesh")}},
		{TEXT("make_flesh_asset"), &McpFlesh::HandleMakeFleshAsset, {TEXT("ChaosFlesh")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireFleshModule, EngineWireFlesh)
