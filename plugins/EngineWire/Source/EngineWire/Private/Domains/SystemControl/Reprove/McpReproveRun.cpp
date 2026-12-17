// Copyright (c) 2025 EngineWire Contributors
//
// One audit run inside a reprove call (McpReprove.h), held to what a direct execute is: the gateway's validation of
// the capability and its exact schema, the gate's authorization for the caller, then the handler with its reply
// captured. An audit that answers on a later tick is collected on the next reprove.

#include "Domains/SystemControl/Reprove/McpReprove.h"

#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "HAL/PlatformTime.h"
#include "MCP/Execute/McpNativeGatewayReceipt.h"
#include "MCP/Execute/McpNativeGatewayValidation.h"
#include "MCP/Registry/McpToolRegistry.h"
#include "MCP/Transport/McpNativeTransport.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace McpReprove
{
namespace
{
// Timings and clocks differ between two runs that found the same thing; a finding is judged without them.
bool Volatile(const FString& Key)
{
	return Key == TEXT("ms") || Key.EndsWith(TEXT("Ms")) || Key.EndsWith(TEXT("Seconds")) || Key == TEXT("timestamp") || Key == TEXT("time");
}

TSharedPtr<FJsonValue> Sorted(const TSharedPtr<FJsonValue>& Value, bool bDropVolatile)
{
	if (!Value.IsValid())
	{
		return Value;
	}
	if (Value->Type == EJson::Array)
	{
		TArray<TSharedPtr<FJsonValue>> Items;
		for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
		{
			Items.Add(Sorted(Item, bDropVolatile));
		}
		return MakeShared<FJsonValueArray>(Items);
	}
	if (Value->Type != EJson::Object || !Value->AsObject().IsValid())
	{
		return Value;
	}
	TArray<FString> Keys;
	for (const auto& Pair : Value->AsObject()->Values)
	{
		const FString Key = McpJsonKey(Pair.Key);
		if (!(bDropVolatile && Volatile(Key)))
		{
			Keys.Add(Key);
		}
	}
	Keys.Sort();
	TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	for (const FString& Key : Keys)
	{
		Out->SetField(Key, Sorted(Value->AsObject()->TryGetField(Key), bDropVolatile));
	}
	return MakeShared<FJsonValueObject>(Out);
}

FString Write(const TSharedPtr<FJsonValue>& Value)
{
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Value, FString(), Writer);
	return Text;
}

const TArray<TSharedPtr<FJsonValue>>* RowsOf(const TSharedPtr<FJsonObject>& Object)
{
	// The names the audits give their findings, in order; else the first array of objects.
	for (const TCHAR* Name : {TEXT("findings"), TEXT("problems"), TEXT("violations"), TEXT("issues"), TEXT("warnings")})
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (Object->TryGetArrayField(Name, Rows))
		{
			return Rows;
		}
	}
	for (const auto& Pair : Object->Values)
	{
		const TArray<TSharedPtr<FJsonValue>>* Each = nullptr;
		if (Pair.Value.IsValid() && Pair.Value->TryGetArray(Each) && Each->Num() > 0 && (*Each)[0]->Type == EJson::Object)
		{
			return Each;
		}
	}
	return nullptr;
}
} // namespace

FString Canonical(const TSharedPtr<FJsonObject>& Params)
{
	return Params.IsValid() ? Write(Sorted(MakeShared<FJsonValueObject>(Params), false)) : FString(TEXT("{}"));
}

TArray<FString> Findings(const TSharedPtr<FJsonObject>& Result)
{
	TArray<FString> Out;
	// Findings grouped by kind ({broken: [...], unused: [...]}, as audit_project gives them): each row under its kind.
	const TSharedPtr<FJsonObject>* Grouped = nullptr;
	if (Result.IsValid() && Result->TryGetObjectField(TEXT("findings"), Grouped))
	{
		for (const auto& Pair : (*Grouped)->Values)
		{
			const TArray<TSharedPtr<FJsonValue>>* Each = nullptr;
			for (int32 At = 0; Pair.Value.IsValid() && Pair.Value->TryGetArray(Each) && At < Each->Num(); ++At)
			{
				TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
				Row->SetStringField(TEXT("kind"), McpJsonKey(Pair.Key));
				Row->SetField(TEXT("finding"), (*Each)[At]);
				Out.Add(Write(Sorted(MakeShared<FJsonValueObject>(Row), true)));
			}
		}
		Out.Sort();
		return Out;
	}
	const TArray<TSharedPtr<FJsonValue>>* Rows = Result.IsValid() ? RowsOf(Result) : nullptr;
	for (int32 At = 0; Rows && At < Rows->Num(); ++At)
	{
		Out.Add(Write(Sorted((*Rows)[At], true)));
	}
	Out.Sort();
	return Out;
}

FString Prepare(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Principal, FAuditRun& Run)
{
	if (!Subsystem.NativeTransport.IsValid())
	{
		Run.ErrorCode = TEXT("UNAVAILABLE");
		return TEXT("an audit is validated by the native MCP gateway, which is off (bEnableNativeMCP).");
	}
	TSharedPtr<FJsonObject> Request = MakeShared<FJsonObject>();
	Request->SetStringField(TEXT("capability"), Run.Capability);
	Request->SetObjectField(TEXT("params"), Run.Params.IsValid() ? Run.Params : MakeShared<FJsonObject>());
	FMcpReceiptContext Context;
	FMcpGatewayExecutePlan Plan;
	const TSharedPtr<FJsonObject> Refusal = ValidateAndResolveGatewayExecute(Request, FMcpToolRegistry::Get(), Subsystem.NativeTransport->GetToolManager(), Context, Plan);
	if (Refusal.IsValid())
	{
		Refusal->TryGetStringField(TEXT("errorCode"), Run.ErrorCode);
		Run.ErrorCode = Run.ErrorCode.IsEmpty() ? FString(TEXT("AUDIT_REFUSED")) : Run.ErrorCode;
		return McpRefusalMessageForReply(Refusal);
	}
	Run.Capability = Plan.CapabilityId;
	Run.Action = Plan.LegacyAction;
	if (!FindFootprint(Run.Action))
	{
		Run.ErrorCode = TEXT("NOT_AN_AUDIT");
		return FString::Printf(TEXT("%s is not an audit reprove knows (%s)."), *Plan.CapabilityId, *FString::Join(KnownAudits(), TEXT(", ")));
	}
	FMcpPrequeueRequest Auth;
	Auth.Principal = &Principal;
	Auth.CapabilityId = Plan.CapabilityId;
	Auth.DispatchAction = Plan.DispatchAction;
	Auth.ResolvedAction = Plan.LegacyAction;
	Auth.Payload = Plan.Arguments;
	const FMcpAuthorizationDecision Decision = McpPrequeueGate::AuthorizeStep(Auth);
	if (!Decision.bAllowed)
	{
		Run.ErrorCode = Decision.ErrorCode;
		return Decision.Message;
	}
	Plan.Arguments->SetStringField(TEXT("subAction"), Plan.LegacyAction);
	Run.DispatchAction = Plan.DispatchAction;
	Run.Arguments = Plan.Arguments;
	return FString();
}

void Dispatch(UEngineWireSubsystem& Subsystem, const FMcpCapabilityPrincipal& Principal, const FString& StepId,
	TSharedPtr<FMcpBridgeWebSocket> Socket, FAuditRun& Run)
{
	FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
	if (!McpPrequeueGate::RememberRequestPrincipal(StepId, Principal))
	{
		Run.bSuccess = false;
		Run.ErrorCode = TEXT("AUTOMATION_QUEUE_FULL");
		Run.Message = TEXT("too many calls are open in the editor to start it; nothing ran");
		return;
	}
	Capture.Begin(StepId, false);
	Run.StartSeconds = FPlatformTime::Seconds();
	const bool bTaken = Subsystem.RunHandlerInProcess(StepId, Run.DispatchAction, Run.Arguments, Socket);
	if (bTaken && !Capture.HasReply(StepId))
	{
		Run.bPending = true;
		return;
	}
	if (!bTaken || !Collect(StepId, Run))
	{
		McpPrequeueGate::ForgetRequestPrincipal(StepId);
		Capture.End(StepId);
		Run.bSuccess = false;
		Run.ErrorCode = TEXT("UNKNOWN_ACTION");
		Run.Message = TEXT("no handler takes it");
	}
}

bool Collect(const FString& StepId, FAuditRun& Run)
{
	FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
	if (!Capture.HasReply(StepId))
	{
		return false;
	}
	McpPrequeueGate::ForgetRequestPrincipal(StepId);
	const FMcpCapturedResponse Reply = Capture.End(StepId);
	Run.bPending = false;
	Run.Ms = (Reply.CapturedSeconds - Run.StartSeconds) * 1000.0;
	Run.bSuccess = Reply.bCaptured && Reply.bSuccess;
	Run.ErrorCode = Reply.ErrorCode;
	Run.Message = Reply.Message;
	Run.Result = Reply.Result;
	return Reply.bCaptured;
}
} // namespace McpReprove
