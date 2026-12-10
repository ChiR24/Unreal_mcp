#include "Core/Subsystem/McpNativePort.h"

#include "EngineWireSettings.h"
#include "HAL/PlatformMisc.h"

#include <atomic>

namespace
{
std::atomic<int32> GListeningPort{ 0 };
}

namespace McpNativePort
{
bool ParseOverride(const FString& Value, int32& OutPort)
{
    int32 Parsed = 0;
    if (!LexTryParseString(Parsed, *Value) || Parsed < 1 || Parsed > 65535)
    {
        return false;
    }
    OutPort = Parsed;
    return true;
}

int32 Resolve(int32 SettingPort, const FString& EnvValue)
{
    int32 Port = SettingPort;
    return !EnvValue.IsEmpty() && ParseOverride(EnvValue, Port) ? Port : SettingPort;
}

int32 Requested(const UEngineWireSettings& Settings)
{
    return Resolve(Settings.NativeMCPPort, FPlatformMisc::GetEnvironmentVariable(TEXT("MCP_NATIVE_PORT")));
}

int32 Listening()
{
    return GListeningPort.load();
}

void SetListening(int32 Port)
{
    GListeningPort.store(Port);
}
}
