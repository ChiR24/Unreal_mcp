// Copyright (c) 2025 EngineWire Contributors
//
// The modular rig solver's module (EngineWireModularRig.Build.cs): EngineWire's StartupModule loads it only where the
// ControlRig module loads, and it registers its solver (Public/McpRigSolvers.h) where it was built with Control Rig's
// modular rig controller.

#include "McpModularRig.h"
#include "Modules/ModuleManager.h"

class FEngineWireModularRigModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_MODULAR_RIG
		IModularFeatures::Get().RegisterModularFeature(McpRig::IModularRigSolver::FeatureName(), &Solver);
#endif
	}
	virtual void ShutdownModule() override
	{
#if MCP_HAS_MODULAR_RIG
		IModularFeatures::Get().UnregisterModularFeature(McpRig::IModularRigSolver::FeatureName(), &Solver);
#endif
	}

private:
#if MCP_HAS_MODULAR_RIG
	class FSolver final : public McpRig::IModularRigSolver
	{
	public:
		virtual bool Assemble(const McpRig::FModularRigRequest& In, McpRig::FModularRigResult& Out) override
		{
			return McpModularRig::Assemble(In, Out);
		}
	};
	FSolver Solver;
#endif
};

IMPLEMENT_MODULE(FEngineWireModularRigModule, EngineWireModularRig)
