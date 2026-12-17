// McpEditorToolsetsCall.cpp — call_editor_tool(_destructive): one tool of Epic's toolset registry,
// run through UToolsetRegistry::ExecuteTool (reflection) and answered when its async result settles.
#include "Domains/ControlEditor/Toolsets/McpEditorToolsets.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "MCP/Gateway/Availability/McpCapabilitySwitches.h"
#include "McpEpicMcpProvider.h"

#include "Containers/Ticker.h"
#include "Dom/JsonValue.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/PlatformTime.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace McpEditorToolsets
{
namespace
{
// A tool that has not settled after this long is reported as timed out; its work may still finish in the editor.
constexpr double MaxWaitSeconds = 600.0;

// The settled state of Epic's UToolCallAsyncResultString: false while the call runs. Value is the tool's JSON output.
bool ReadSettled(UObject* Pending, bool& bOutOk, FString& OutValue, FString& OutError)
{
    UClass* Class = Pending ? Pending->GetClass() : nullptr;
    const FBoolProperty* Complete = Class ? FindFProperty<FBoolProperty>(Class, TEXT("bIsComplete")) : nullptr;
    if (!Complete || !Complete->GetPropertyValue_InContainer(Pending))
    {
        return false;
    }
    const FStrProperty* ErrorField = FindFProperty<FStrProperty>(Class, TEXT("Error"));
    const FStrProperty* ValueField = FindFProperty<FStrProperty>(Class, TEXT("Value"));
    OutError = ErrorField ? ErrorField->GetPropertyValue_InContainer(Pending) : FString();
    OutValue = ValueField ? ValueField->GetPropertyValue_InContainer(Pending) : FString();
    bOutOk = OutError.IsEmpty();
    return true;
}

void Reply(UEngineWireSubsystem* Self, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const FString& RequestId,
           const FString& ToolName, EToolClass Class, bool bOk, const FString& Value, const FString& Error)
{
    if (!bOk)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s failed: %s"), *ToolName, *Error),
                                  TEXT("EDITOR_TOOL_FAILED"));
        return;
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("toolName"), ToolName);
    Result->SetStringField(TEXT("effect"), ToolClassName(Class));
    TSharedPtr<FJsonValue> Output;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Value);
    if (!Value.IsEmpty() && FJsonSerializer::Deserialize(Reader, Output) && Output.IsValid())
    {
        Result->SetField(TEXT("output"), Output);
    }
    else
    {
        Result->SetStringField(TEXT("output"), Value);
    }
    Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Ran %s"), *ToolName), Result);
}

// Starts the call and returns Epic's pending result object, or null with OutError.
UObject* StartCall(const FString& Toolset, const FString& Tool, const FString& InputJson, FString& OutError)
{
    UClass* Registry = FindObject<UClass>(nullptr, TEXT("/Script/ToolsetRegistry.ToolsetRegistry"));
    UFunction* Execute = Registry ? Registry->FindFunctionByName(TEXT("ExecuteTool")) : nullptr;
    const FObjectPropertyBase* Return = Execute ? CastField<FObjectPropertyBase>(Execute->GetReturnProperty()) : nullptr;
    if (!Return)
    {
        OutError = TEXT("The toolset registry has no ExecuteTool function in this engine build.");
        return nullptr;
    }
    FMcpScopedParamBlock Block(Execute);
    TSharedPtr<FJsonObject> Args = MakeShared<FJsonObject>();
    Args->SetStringField(TEXT("ToolsetName"), Toolset);
    Args->SetStringField(TEXT("ToolName"), Tool);
    Args->SetStringField(TEXT("JsonInput"), InputJson);
    TArray<TSharedPtr<FJsonValue>> Unset;
    if (!McpBindJsonArgsToParams(Execute, Args, Block.Data(), Unset, OutError))
    {
        return nullptr;
    }
    Registry->GetDefaultObject()->ProcessEvent(Execute, Block.Data());
    UObject* Pending = Return->GetObjectPropertyValue_InContainer(Block.Data());
    if (!Pending)
    {
        OutError = TEXT("The toolset registry returned no result object.");
    }
    return Pending;
}
} // namespace

bool HandleCallTool(UEngineWireSubsystem* Self, const FString& RequestId,
                    const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket,
                    bool bDestructiveAllowed)
{
    if (RefuseWhileOff(Self, RequestId, Socket))
    {
        return true;
    }
    FString Requested;
    if (!Payload->TryGetStringField(TEXT("toolName"), Requested) || Requested.IsEmpty())
    {
        Self->SendAutomationError(Socket, RequestId,
            TEXT("toolName is required: the full Toolset.Tool name that list_editor_toolsets shows."), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Toolsets;
    FString Error;
    if (!ReadToolsets(Toolsets, Error))
    {
        SendUnavailable(Self, RequestId, Socket, Error);
        return true;
    }
    const TSharedPtr<FJsonObject> Schema = FindTool(Toolsets, Requested);
    FString ToolName;
    if (!Schema.IsValid() || !Schema->TryGetStringField(TEXT("name"), ToolName))
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No registered toolset has a tool named '%s'. "
            "list_editor_toolsets lists them (query narrows the list)."), *Requested), TEXT("EDITOR_TOOL_NOT_FOUND"));
        return true;
    }
    const EToolClass Class = ClassifyTool(ToolName, Schema, AnyAnnotated(Toolsets));
    if (Class == EToolClass::Blocked)
    {
        const bool bOwnToolset = ToolName.StartsWith(FString(IMcpEpicMcpProvider::ToolsetName()) + TEXT("."), ESearchCase::IgnoreCase);
        Self->SendAutomationError(Socket, RequestId, bOwnToolset
            ? FString::Printf(TEXT("%s is EngineWire's own toolset, registered for Epic's MCP server: run the EngineWire "
                "capability itself instead."), *ToolName)
            : FString::Printf(TEXT("%s is not called: it would run code outside this plugin's console and script policy."), *ToolName),
            TEXT("EDITOR_TOOL_BLOCKED"));
        return true;
    }
    if (Class == EToolClass::Destructive && !bDestructiveAllowed)
    {
        Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s may delete or reset editor state (%s). Run it "
            "with control_editor.call_editor_tool_destructive, which needs elevated consent."), *ToolName,
            AnyAnnotated(Toolsets) ? TEXT("its registry marks it execute, not read or write") : TEXT("its name starts with a destructive verb")),
            TEXT("DESTRUCTIVE_EDITOR_TOOL"));
        return true;
    }

    FString InputJson = TEXT("{}");
    const TSharedPtr<FJsonObject>* Input = nullptr;
    if (Payload->TryGetObjectField(TEXT("input"), Input) && Input && Input->IsValid())
    {
        InputJson.Reset();
        const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
            TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&InputJson);
        FJsonSerializer::Serialize(Input->ToSharedRef(), Writer);
    }
    FString Toolset;
    FString Tool;
    ToolName.Split(TEXT("."), &Toolset, &Tool, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
    UObject* Pending = StartCall(Toolset, Tool, InputJson, Error);
    if (!Pending)
    {
        Self->SendAutomationError(Socket, RequestId, Error, TEXT("EDITOR_TOOL_FAILED"));
        return true;
    }

    bool bOk = false;
    FString Value;
    if (ReadSettled(Pending, bOk, Value, Error))
    {
        Reply(Self, Socket, RequestId, ToolName, Class, bOk, Value, Error);
        return true;
    }
    // Epic keeps the result alive only inside its own completion callback, so hold it until it settles.
    const TSharedPtr<TStrongObjectPtr<UObject>> Held = MakeShared<TStrongObjectPtr<UObject>>(Pending);
    TWeakObjectPtr<UEngineWireSubsystem> WeakSelf(Self);
    const double Deadline = FPlatformTime::Seconds() + MaxWaitSeconds;
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [WeakSelf, Held, Socket, RequestId, ToolName, Class, Deadline](float) {
            if (!WeakSelf.IsValid())
            {
                return false;
            }
            bool bSettledOk = false;
            FString SettledValue;
            FString SettledError;
            // Answered from the core ticker, after the dispatch ended: inside the request's brackets again (principal,
            // change watch, undo block, journal), which a reply sent straight from here would skip.
            UEngineWireSubsystem* Live = WeakSelf.Get();
            if (ReadSettled(Held->Get(), bSettledOk, SettledValue, SettledError))
            {
                Live->RunLatentReply(RequestId, TEXT("control_editor call_editor_tool"),
                    [Live, Socket, RequestId, ToolName, Class, bSettledOk, SettledValue, SettledError]() {
                        Reply(Live, Socket, RequestId, ToolName, Class, bSettledOk, SettledValue, SettledError);
                    });
                return false;
            }
            if (FPlatformTime::Seconds() > Deadline)
            {
                Live->RunLatentReply(RequestId, TEXT("control_editor call_editor_tool"), [Live, Socket, RequestId, ToolName]() {
                    Live->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("%s did not finish within %.0f s; "
                        "its work may still complete in the editor."), *ToolName, MaxWaitSeconds), TEXT("EDITOR_TOOL_TIMEOUT"));
                });
                return false;
            }
            return true;
        }), 0.05f);
    return true;
}

bool AnyAnnotated(const TArray<TSharedPtr<FJsonValue>>& Toolsets)
{
    for (const TSharedPtr<FJsonValue>& Value : Toolsets)
    {
        const TSharedPtr<FJsonObject>* Toolset = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
        if (!Value.IsValid() || !Value->TryGetObject(Toolset) || !(*Toolset)->TryGetArrayField(TEXT("tools"), Tools))
        {
            continue;
        }
        for (const TSharedPtr<FJsonValue>& Tool : *Tools)
        {
            const TSharedPtr<FJsonObject>* Object = nullptr;
            if (Tool.IsValid() && Tool->TryGetObject(Object) && (*Object)->HasField(TEXT("annotations")))
            {
                return true;
            }
        }
    }
    return false;
}

void SendUnavailable(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                     const FString& Error)
{
    // The plugin that is off, when this engine has it: the registry first, then the toolsets it lists.
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    for (const TCHAR* Plugin : {TEXT("ToolsetRegistry"), TEXT("AllToolsets")})
    {
        const TSharedPtr<IPlugin> Found = IPluginManager::Get().FindPlugin(Plugin);
        if (Found.IsValid() && !Found->IsEnabled())
        {
            TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
            Params->SetStringField(TEXT("pluginName"), Plugin);
            TSharedPtr<FJsonObject> Next = MakeShared<FJsonObject>();
            Next->SetStringField(TEXT("operation"), TEXT("execute"));
            Next->SetStringField(TEXT("tool"), TEXT("system_control"));
            Next->SetStringField(TEXT("action"), TEXT("enable_plugin"));
            Next->SetObjectField(TEXT("params"), Params);
            Result->SetObjectField(TEXT("nextCall"), Next);
            break;
        }
    }
    Self->SendAutomationResponse(Socket, RequestId, false, Error, Result, TEXT("EDITOR_TOOLSETS_UNAVAILABLE"));
}

bool RefuseWhileOff(UEngineWireSubsystem* Self, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (McpEpicMcp::IntegrationOn())
    {
        return false;
    }
    Self->SendAutomationError(Socket, RequestId, TEXT("EngineWire's Epic MCP integration is off, so Epic's editor toolsets ")
        TEXT("are not part of EngineWire. ") + McpCapabilitySwitches::HowToTurnOn(TEXT("EpicMcp")), TEXT("SWITCHED_OFF"));
    return true;
}
} // namespace McpEditorToolsets
