// Copyright (c) 2025 EngineWire Contributors
//
// The online sessions pack (v2 L3): the test_matchmaking action it adds to manage_networking. It links the Online
// Subsystem plugins, so EngineWire's StartupModule loads it only where their modules load (EngineWireOnlineSessions.Build.cs).

#include "Matchmaking/McpMatchmaking.h"
#include "McpActionPack.h"
#include "Modules/ModuleManager.h"

class FEngineWireOnlineSessionsModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		Networking.Register();
	}
	virtual void ShutdownModule() override
	{
		Networking.Unregister();
	}

private:
	FMcpActionPack Networking{TEXT("manage_networking"), {
		{TEXT("test_matchmaking"), &McpMatchmaking::HandleTestMatchmaking, {}},
	}};
};

IMPLEMENT_MODULE(FEngineWireOnlineSessionsModule, EngineWireOnlineSessions)
