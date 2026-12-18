// Copyright (c) 2025 EngineWire Contributors
//
// EngineWire's bridge to RigLogic and the MetaHuman SDK (EngineWireRigLogic.Build.cs says why it is a plugin of its
// own): MetaHuman DNA rig profiles pruned per LOD and their performance checks (animation_physics compile_rig_profile,
// verify_rig_performance), and MetaHuman Animator performances processed from audio to drive them (process_face_performance). EngineWireCharacter keeps the actions' entries and refuses them while this plugin is off;
// once it is on, they come here.

#include "McpActionPack.h"
#include "Modules/ModuleManager.h"
#include "Rig/McpRigActions.h"
#include "Rig/McpRigCompileRecord.h"

class FEngineWireRigLogicModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Pack.Register();
#if MCP_HAS_RIGLOGIC
		McpRig::PutBackUnfinishedCompiles(); // a compile the editor did not finish, before anything loads what it wrote
#endif
	}
	virtual void ShutdownModule() override { Pack.Unregister(); }

private:
	FMcpActionPack Pack{TEXT("animation_physics"), {
		{TEXT("compile_rig_profile"), &McpRig::HandleCompileRigProfile, {TEXT("RigLogic")}},
		{TEXT("verify_rig_performance"), &McpRig::HandleVerifyRigPerformance, {TEXT("RigLogic")}},
		{TEXT("process_face_performance"), &McpRig::HandleProcessFacePerformance, {TEXT("MetaHuman")}},
	}};
};

IMPLEMENT_MODULE(FEngineWireRigLogicModule, EngineWireRigLogic)
