// Copyright (c) 2025 EngineWire Contributors
//
// The Full Body IK solver's module (EngineWireFullBodyIK.Build.cs): EngineWire's StartupModule loads it only where the
// IKRig module loads, and it registers its solver (Public/McpRigSolvers.h) where it was built with the IK Rig's FBIK
// solver struct.

#include "McpFootLockSolve.h"
#include "Modules/ModuleManager.h"

class FEngineWireFullBodyIKModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if MCP_HAS_FBIK
		IModularFeatures::Get().RegisterModularFeature(McpRig::IFullBodyIKSolver::FeatureName(), &Solver);
#endif
	}
	virtual void ShutdownModule() override
	{
#if MCP_HAS_FBIK
		IModularFeatures::Get().UnregisterModularFeature(McpRig::IFullBodyIKSolver::FeatureName(), &Solver);
#endif
	}

private:
#if MCP_HAS_FBIK
	class FSolver final : public McpRig::IFullBodyIKSolver
	{
	public:
		virtual UClass* RigClass() const override
		{
			return McpFullBodyIK::FootLockRigClass();
		}
		virtual bool SolveFootLock(const McpRig::FFootLockRequest& In, McpRig::FFootLockResult& Out) override
		{
			return McpFullBodyIK::SolveFootLock(In, Out);
		}
	};
	FSolver Solver;
#endif
};

IMPLEMENT_MODULE(FEngineWireFullBodyIKModule, EngineWireFullBodyIK)
