// McpRemoteRequestLogTests.cpp — every request that comes through the remote door ends with one Output Log line: what
// came in (method, path, JSON-RPC call by name), the app it acted as, its first answer, and the request id a tool call's
// result follows under. A connect link's code, a search's words and a call's params never appear in it, and a character
// the internet sent that could break the line is replaced. A request on the local door writes no such line.

#include "MCP/RemoteAccess/McpRemoteAccess.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTLS.h"
#include "MCP/Transport/McpNativeTransportConnectionTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace McpRemoteRequestLogTest
{
class FCapture : public FOutputDevice
{
public:
	FCapture() { GLog->AddOutputDevice(this); }
	virtual ~FCapture() override { GLog->RemoveOutputDevice(this); }
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }
	virtual void Serialize(const TCHAR* V, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (V && Category == LogMcpRemoteAccess.GetCategoryName() && FPlatformTLS::GetCurrentThreadId() == ThreadId)
		{
			FScopeLock Lock(&Guard);
			Lines.Add(V);
		}
	}
	TArray<FString> Take()
	{
		GLog->Flush();
		FScopeLock Lock(&Guard);
		return MoveTemp(Lines);
	}

private:
	const uint32 ThreadId = FPlatformTLS::GetCurrentThreadId();
	FCriticalSection Guard;
	TArray<FString> Lines;
};

FParsedHttpRequest Request(const TCHAR* Method, const FString& Path)
{
	FParsedHttpRequest Parsed;
	Parsed.Method = Method;
	Parsed.Path = Path;
	return Parsed;
}

TSharedPtr<FJsonObject> ToolCall(const TFunctionRef<void(FJsonObject&)> Fill)
{
	TSharedPtr<FJsonObject> Arguments = MakeShared<FJsonObject>();
	Fill(*Arguments);
	TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
	Params->SetStringField(TEXT("name"), TEXT("unreal"));
	Params->SetObjectField(TEXT("arguments"), Arguments);
	return Params;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpRemoteRequestLogTest,
	"EngineWire.RemoteAccess.RequestLog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRemoteRequestLogTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpRemoteRequestLogTest;
	FCapture Capture;
	{
		McpRemoteDoor::FScope Scope(true);
		McpRemoteDoor::NoteRequest(Request(TEXT("POST"), TEXT("/connect/lnkSecretCode42/mcp")));
		McpRemoteDoor::NoteStatus(401);
		McpRemoteDoor::NoteStatus(500);
	}
	TArray<FString> Lines = Capture.Take();
	TestEqual(TEXT("a remote request writes one line"), Lines.Num(), 1);
	const FString Link = Lines.Num() ? Lines[0] : FString();
	TestTrue(TEXT("it says what came in and its first answer"), Link.Contains(TEXT("POST /connect/... from the internet, answered 401 in ")));
	TestFalse(TEXT("a connect link's code is never in it"), Link.Contains(TEXT("lnkSecretCode42")));
	TestFalse(TEXT("a later status does not replace the answer sent"), Link.Contains(TEXT("500")));

	{
		McpRemoteDoor::FScope Scope(true);
		McpRemoteDoor::NoteRequest(Request(TEXT("POST"), TEXT("/mcp")));
		FMcpCapabilityPrincipal Principal;
		Principal.Identity = TEXT("scoped:logtest");
		Principal.bAuthenticated = true;
		McpRemoteDoor::NoteCaller(Principal);
		McpRemoteDoor::NoteCall(TEXT("tools/call"), ToolCall([](FJsonObject& Args)
		{
			Args.SetStringField(TEXT("operation"), TEXT("execute"));
			Args.SetStringField(TEXT("capability"), TEXT("manage_level.get_summary"));
			Args.SetStringField(TEXT("query"), TEXT("private words"));
			TSharedPtr<FJsonObject> CallParams = MakeShared<FJsonObject>();
			CallParams->SetStringField(TEXT("levelPath"), TEXT("/Game/PrivateLevel"));
			Args.SetObjectField(TEXT("params"), CallParams);
		}));
		McpRemoteDoor::NoteStatus(200);
		McpRemoteDoor::NoteStreamed(TEXT("req-log-1"));
	}
	Lines = Capture.Take();
	const FString Call = Lines.Num() ? Lines[0] : FString();
	TestTrue(TEXT("a tool call names its call, by capability, and the app"),
		Call.Contains(TEXT("POST /mcp tools/call unreal execute manage_level.get_summary by scoped:logtest from the internet, answered 200")));
	TestTrue(TEXT("and the request its result follows under"), Call.Contains(TEXT("its result follows as request req-log-1")));
	TestFalse(TEXT("a call's words and params are never in it"), Call.Contains(TEXT("private")) || Call.Contains(TEXT("PrivateLevel")));

	{
		McpRemoteDoor::FScope Scope(true);
		McpRemoteDoor::NoteRequest(Request(TEXT("POST"), TEXT("/mcp\x01\x7f")));
		McpRemoteDoor::NoteCall(TEXT("tools/call"), ToolCall([](FJsonObject& Args)
		{
			Args.SetStringField(TEXT("operation"), TEXT("execute"));
			Args.SetStringField(TEXT("tool"), TEXT("control_actor\nforged line"));
			Args.SetStringField(TEXT("action"), TEXT("spawn"));
		}));
	}
	Lines = Capture.Take();
	const FString Odd = Lines.Num() ? Lines[0] : FString();
	TestTrue(TEXT("a call by tool and action names both, with what could break the line replaced"),
		Odd.Contains(TEXT("tools/call unreal execute control_actor?forged line.spawn")) && !Odd.Contains(TEXT("\n")));
	TestTrue(TEXT("so is a control character in the path; unanswered is said"), Odd.Contains(TEXT("POST /mcp?")) && Odd.Contains(TEXT("closed unanswered")));

	{
		McpRemoteDoor::FScope Scope(false);
		McpRemoteDoor::NoteRequest(Request(TEXT("POST"), TEXT("/mcp")));
		McpRemoteDoor::NoteStatus(200);
		TestFalse(TEXT("the local door is not remote"), McpRemoteDoor::IsRemoteRequest());
	}
	TestEqual(TEXT("a request on the local door writes no line"), Capture.Take().Num(), 0);
	return true;
}
#endif
