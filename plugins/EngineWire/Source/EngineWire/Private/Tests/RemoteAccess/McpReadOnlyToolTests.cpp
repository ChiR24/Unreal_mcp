// McpReadOnlyToolTests.cpp — unreal_look, the read-only twin of unreal that apps signed in from outside get: a call
// made through it is refused at validation, before anything reaches the editor queue, unless its capability only reads;
// the refusal names the unreal tool and carries the same call to send there. Through unreal the same call is not
// refused for that reason.

#include "MCP/DynamicTools/McpDynamicToolManager.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Protocol/McpModernRequest.h"
#include "MCP/Registry/McpToolRegistry.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

namespace McpReadOnlyToolTest
{
TSharedPtr<FJsonObject> ExecuteCall(const TCHAR* Capability)
{
	TSharedPtr<FJsonObject> Call = MakeShared<FJsonObject>();
	Call->SetStringField(TEXT("capability"), Capability);
	Call->SetObjectField(TEXT("params"), MakeShared<FJsonObject>());
	return Call;
}

// The refusal validation gives a call, through unreal_look or through unreal; null when it is taken.
TSharedPtr<FJsonObject> Validate(const TSharedPtr<FJsonObject>& Call, bool bThroughLook)
{
	McpModern::FCall Modern = McpModern::Current();
	Modern.bReadOnlyTool = bThroughLook;
	const McpModern::FScope Scope(Modern);
	FMcpDynamicToolManager Tools;
	Tools.Initialize(FMcpToolRegistry::Get(), true);
	FMcpReceiptContext Context;
	FMcpGatewayExecutePlan Plan;
	return ValidateAndResolveGatewayExecute(Call, FMcpToolRegistry::Get(), Tools, Context, Plan);
}

FString CodeOf(const TSharedPtr<FJsonObject>& Refusal)
{
	FString Code;
	if (Refusal.IsValid())
	{
		Refusal->TryGetStringField(TEXT("errorCode"), Code);
	}
	return Code;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMcpReadOnlyToolTest,
	"EngineWire.RemoteAccess.ReadOnlyTool",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpReadOnlyToolTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace McpReadOnlyToolTest;
	const TCHAR* const Changes[] = { TEXT("control_actor.spawn"), TEXT("control_actor.delete") };
	for (const TCHAR* Capability : Changes)
	{
		const TSharedPtr<FJsonObject> Call = ExecuteCall(Capability);
		const TSharedPtr<FJsonObject> Refusal = Validate(Call, true);
		TestEqual(*FString::Printf(TEXT("unreal_look refuses %s"), Capability), CodeOf(Refusal), FString(TEXT("READ_ONLY_TOOL")));
		FString NextTool;
		const TSharedPtr<FJsonObject>* NextCall = nullptr;
		TestTrue(TEXT("naming the unreal tool"), Refusal.IsValid() && Refusal->TryGetStringField(TEXT("nextTool"), NextTool)
			&& NextTool == TEXT("unreal"));
		TestTrue(TEXT("with the same call to send there"), Refusal.IsValid() && Refusal->TryGetObjectField(TEXT("nextCall"), NextCall)
			&& NextCall && (*NextCall)->GetStringField(TEXT("capability")) == Capability);
		TestNotEqual(*FString::Printf(TEXT("unreal does not refuse %s for that"), Capability), CodeOf(Validate(Call, false)),
			FString(TEXT("READ_ONLY_TOOL")));
	}
	const TCHAR* const Reads[] = { TEXT("control_actor.list"), TEXT("control_actor.find") };
	for (const TCHAR* Capability : Reads)
	{
		TestNotEqual(*FString::Printf(TEXT("unreal_look runs %s, which only reads"), Capability),
			CodeOf(Validate(ExecuteCall(Capability), true)), FString(TEXT("READ_ONLY_TOOL")));
	}
	TestFalse(TEXT("the read-only mark ends with the call"), McpModern::Current().bReadOnlyTool);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
