// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to TextureGraph (EngineWireTextureGraph.Build.cs says why it is a plugin of its own): PBR texture
// graphs compiled from a node DAG (manage_geometry compile_texture_graph). EngineWireCharacter keeps the action's entry
// and refuses it while this plugin is off; once it is on, it comes here.

#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "TexGraph/McpTexGraphActions.h"

class FEngineWireTextureGraphModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("manage_geometry"), {
		{TEXT("compile_texture_graph"), &McpTexGraph::HandleCompileTextureGraph, {TEXT("TextureGraph")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireTextureGraphModule, EngineWireTextureGraph)
