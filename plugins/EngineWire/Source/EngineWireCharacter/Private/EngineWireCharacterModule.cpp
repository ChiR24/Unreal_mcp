// Copyright (c) 2025 EngineWire Contributors
//
// The Character domain pack (v2 L3): the groom actions (verify_groom, make_groom, bind_groom), the Mutable
// customizable object actions (verify_customizable_object, make_customizable_object) and the facial animation actions
// (verify_facial_animation, clean_facial_animation, retarget_facial_animation, make_lipsync) it adds to animation_physics. EngineWire's StartupModule loads this module.
// The groom and Mutable actions link their plugins, so they run in the EngineWireGroom and EngineWireMutable bridge
// plugins; this pack refuses them while that bridge is off.

#include "Facial/McpFacial.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireCharacterModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override { AnimationPhysics.Register(); }
	virtual void ShutdownModule() override { AnimationPhysics.Unregister(); }

private:
	FMcpActionPack AnimationPhysics{TEXT("animation_physics"), {
		{TEXT("verify_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("make_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("bind_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("verify_customizable_object"), nullptr, {TEXT("Mutable")}, TEXT("EngineWireMutable")},
		{TEXT("make_customizable_object"), nullptr, {TEXT("Mutable")}, TEXT("EngineWireMutable")},
		{TEXT("verify_facial_animation"), &McpFacial::HandleVerifyFacialAnimation, {}},
		{TEXT("clean_facial_animation"), &McpFacial::HandleCleanFacialAnimation, {}},
		{TEXT("retarget_facial_animation"), &McpFacial::HandleRetargetFacialAnimation, {}},
		{TEXT("make_lipsync"), &McpFacial::HandleMakeLipSync, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireCharacterModule, EngineWireCharacter)
