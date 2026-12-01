// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to Mutable (EngineWireMutable.Build.cs says why it is a plugin of its own): Mutable customizable objects (animation_physics verify_customizable_object, make_customizable_object).
// EngineWireCharacter keeps these actions' entries and refuses them while this plugin is off; once it is on, they come here.

#include "Mutable/McpMutable.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireMutableModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { Pack.Register(); }
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("verify_customizable_object"), &McpMutable::HandleVerifyCustomizableObject, {TEXT("Mutable")}},
		{TEXT("make_customizable_object"), &McpMutable::HandleMakeCustomizableObject, {TEXT("Mutable")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireMutableModule, EngineWireMutable)
