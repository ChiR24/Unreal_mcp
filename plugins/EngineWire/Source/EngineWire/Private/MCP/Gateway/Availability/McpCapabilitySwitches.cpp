// McpCapabilitySwitches.cpp — see header.
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "McpEpicMcpProvider.h"

namespace
{
struct FMcpSwitch
{
	const TCHAR* Name;
	bool (*IsOn)();
	FString (*How)();
};

bool EpicMcpOn() { return McpEpicMcp::IntegrationOn(); }

FString EpicMcpHow()
{
	return FString::Printf(TEXT("Turn on Use Epic's Unreal MCP (Project Settings > Plugins > EngineWire > Advanced > Epic MCP, "
		"bEnableEpicMcp in DefaultGame.ini), or start the editor with %s=1 in its environment, which overrides the setting."),
		McpEpicMcp::IntegrationEnvVar());
}

const FMcpSwitch Switches[] = {
	{TEXT("EpicMcp"), &EpicMcpOn, &EpicMcpHow},
};

const FMcpSwitch* Find(const FString& Name)
{
	for (const FMcpSwitch& Switch : Switches)
	{
		if (Name.Equals(Switch.Name, ESearchCase::CaseSensitive)) return &Switch;
	}
	return nullptr;
}
}

namespace McpCapabilitySwitches
{
bool IsOn(const FString& Name)
{
	const FMcpSwitch* Switch = Find(Name);
	return Switch && Switch->IsOn();
}

FString HowToTurnOn(const FString& Name)
{
	const FMcpSwitch* Switch = Find(Name);
	return Switch ? Switch->How() : FString::Printf(TEXT("No switch is named '%s' in this build of EngineWire."), *Name);
}

TArray<FString> Known()
{
	TArray<FString> Out;
	for (const FMcpSwitch& Switch : Switches) Out.Add(Switch.Name);
	return Out;
}
}

FString McpSwitchedOff(const FMcpCapabilityRecord& Record)
{
	const TArray<TSharedPtr<FJsonValue>>* Listed = nullptr;
	if (Record.Availability.IsValid() && Record.Availability->TryGetArrayField(TEXT("switches"), Listed) && Listed)
	{
		for (const TSharedPtr<FJsonValue>& Value : *Listed)
		{
			const FString Name = Value.IsValid() ? Value->AsString() : FString();
			if (!McpCapabilitySwitches::IsOn(Name))
			{
				return Name.IsEmpty() ? FString(TEXT("(unnamed)")) : Name; // fail closed on a malformed entry
			}
		}
	}
	return FString();
}
