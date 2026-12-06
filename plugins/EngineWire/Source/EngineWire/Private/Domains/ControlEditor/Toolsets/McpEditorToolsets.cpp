#include "Domains/ControlEditor/Toolsets/McpEditorToolsets.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"

#include "EngineWireSubsystem.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Reflection/McpReflectedInvoke.h"
#include "McpEpicMcpProvider.h"

#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"

namespace McpEditorToolsets
{
namespace
{
const TCHAR* const UnavailableMessage =
    TEXT("Epic's editor toolsets are not loaded. They ship with Unreal Engine 5.8: enable the Toolset Registry plugin ")
    TEXT("and the toolsets to expose (All Toolsets enables every one), then restart the editor.");

// True when Tool starts with one of Verbs as a whole word: "Get" matches GetActors, not Getaway.
bool StartsWithVerb(const FString& Tool, std::initializer_list<const TCHAR*> Verbs)
{
    for (const TCHAR* Verb : Verbs)
    {
        const int32 Len = FCString::Strlen(Verb);
        if (Tool.StartsWith(Verb, ESearchCase::CaseSensitive) && (Tool.Len() == Len || !FChar::IsLower(Tool[Len])))
        {
            return true;
        }
    }
    return false;
}

// Every word of Query (any case) appears in the tool's name or description.
bool MatchesQuery(const FString& Name, const FString& Description, const TArray<FString>& Words)
{
    for (const FString& Word : Words)
    {
        if (!Name.Contains(Word) && !Description.Contains(Word))
        {
            return false;
        }
    }
    return true;
}
} // namespace

// The access mode a registry bakes into a tool's schema (annotations.accessMode, from UE 5.9), empty when it has none.
FString AccessMode(const TSharedPtr<FJsonObject>& Schema)
{
    const TSharedPtr<FJsonObject>* Annotations = nullptr;
    FString Mode;
    if (Schema.IsValid() && Schema->TryGetObjectField(TEXT("annotations"), Annotations))
    {
        (*Annotations)->TryGetStringField(TEXT("accessMode"), Mode);
    }
    return Mode;
}

EToolClass ClassifyTool(const FString& FullToolName, const TSharedPtr<FJsonObject>& Schema, bool bRegistryAnnotates)
{
    FString Toolset;
    FString Tool;
    if (!FullToolName.Split(TEXT("."), &Toolset, &Tool, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
    {
        Tool = FullToolName;
    }
    const FString Lower = FullToolName.ToLower();
    if (Lower.Contains(TEXT("python")) || Lower.Contains(TEXT("console")) || Lower.Contains(TEXT("shell")))
    {
        return EToolClass::Blocked;
    }
    // ConfigSettingsToolset reads and writes any settings section, this plugin's own included: its capability token
    // and its token and loopback switches. Project settings go through system_control, which refuses that section.
    if (Lower.StartsWith(TEXT("configsettingstoolset.")))
    {
        return EToolClass::Blocked;
    }
    // EngineWire's own toolset (EngineWireEpicMcp registers it for Epic's server) runs its calls back through this
    // plugin's /mcp under its profile's token: called from here it would trade the caller's scopes for that profile's.
    if (Toolset.Equals(IMcpEpicMcpProvider::ToolsetName(), ESearchCase::IgnoreCase))
    {
        return EToolClass::Blocked;
    }
    // A destroying verb is destructive whatever a registry says of the tool: the stricter of the two holds.
    if (StartsWithVerb(Tool, {TEXT("Delete"), TEXT("Remove"), TEXT("Destroy"), TEXT("Clear"), TEXT("Reset"),
                              TEXT("Purge"), TEXT("Discard"), TEXT("Revert"), TEXT("Wipe"), TEXT("Erase"), TEXT("Kill"),
                              TEXT("Drop"), TEXT("Uninstall"), TEXT("Unregister")}))
    {
        return EToolClass::Destructive;
    }
    // Otherwise a registry that states each tool's access mode is believed over the verb: read and write as stated,
    // anything else (execute) as destructive. Where it states modes, a tool without one is execute, as it treats it.
    const FString Mode = AccessMode(Schema);
    if (!Mode.IsEmpty() || bRegistryAnnotates)
    {
        return Mode == TEXT("read") ? EToolClass::Read : Mode == TEXT("write") ? EToolClass::Write : EToolClass::Destructive;
    }
    if (StartsWithVerb(Tool, {TEXT("Get"), TEXT("List"), TEXT("Find"), TEXT("Search"), TEXT("Is"), TEXT("Has"),
                              TEXT("Can"), TEXT("Read"), TEXT("Query"), TEXT("Describe"), TEXT("Inspect"), TEXT("Count"),
                              TEXT("Validate"), TEXT("Capture"), TEXT("Resolve"), TEXT("Parse"), TEXT("Extract")}))
    {
        return EToolClass::Read;
    }
    return EToolClass::Write;
}

const TCHAR* ToolClassName(EToolClass Class)
{
    switch (Class)
    {
    case EToolClass::Read: return TEXT("read");
    case EToolClass::Destructive: return TEXT("destructive");
    case EToolClass::Blocked: return TEXT("blocked");
    default: return TEXT("write");
    }
}

bool ReadToolsets(TArray<TSharedPtr<FJsonValue>>& OutToolsets, FString& OutError)
{
    UClass* Registry = FindObject<UClass>(nullptr, TEXT("/Script/ToolsetRegistry.ToolsetRegistry"));
    UFunction* Function = Registry ? Registry->FindFunctionByName(TEXT("GetAllToolsetJsonSchemas")) : nullptr;
    const FStrProperty* Return = Function ? CastField<FStrProperty>(Function->GetReturnProperty()) : nullptr;
    if (!Return)
    {
        OutError = UnavailableMessage;
        return false;
    }
    FMcpScopedParamBlock Block(Function);
    Registry->GetDefaultObject()->ProcessEvent(Function, Block.Data());
    const FString Json = Return->GetPropertyValue_InContainer(Block.Data());
    OutToolsets.Reset();
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
    if (Json.IsEmpty() || !FJsonSerializer::Deserialize(Reader, OutToolsets))
    {
        // An empty answer is the registry's own "no editor subsystem" case.
        OutError = Json.IsEmpty() ? FString(UnavailableMessage) : TEXT("The toolset registry answered with schemas that are not a JSON list.");
        return false;
    }
    return true;
}

TSharedPtr<FJsonObject> FindTool(const TArray<TSharedPtr<FJsonValue>>& Toolsets, const FString& FullToolName)
{
    for (const TSharedPtr<FJsonValue>& Value : Toolsets)
    {
        const TSharedPtr<FJsonObject>* Toolset = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
        if (!Value.IsValid() || !Value->TryGetObject(Toolset) || !(*Toolset)->TryGetArrayField(TEXT("tools"), Tools))
        {
            continue;
        }
        for (const TSharedPtr<FJsonValue>& ToolValue : *Tools)
        {
            const TSharedPtr<FJsonObject>* Tool = nullptr;
            FString Name;
            if (ToolValue.IsValid() && ToolValue->TryGetObject(Tool) && (*Tool)->TryGetStringField(TEXT("name"), Name) &&
                Name.Equals(FullToolName, ESearchCase::IgnoreCase))
            {
                return *Tool;
            }
        }
    }
    return nullptr;
}

bool HandleListToolsets(UEngineWireSubsystem* Self, const FString& RequestId,
                        const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    if (RefuseWhileOff(Self, RequestId, Socket))
    {
        return true;
    }
    TArray<TSharedPtr<FJsonValue>> Toolsets;
    FString Error;
    if (!ReadToolsets(Toolsets, Error))
    {
        SendUnavailable(Self, RequestId, Socket, Error);
        return true;
    }
    FString ToolName, Query, OnlyToolset;
    Payload->TryGetStringField(TEXT("toolName"), ToolName);
    Payload->TryGetStringField(TEXT("query"), Query);
    Payload->TryGetStringField(TEXT("toolset"), OnlyToolset);
    const int32 Limit = FMath::Clamp(GetJsonIntField(Payload, TEXT("limit"), 50), 1, 200);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    // A toolset's name sent as toolName lists that toolset's tools (a recorded run sent one and was refused).
    const bool bToolsetName = !ToolName.IsEmpty() && !FindTool(Toolsets, ToolName).IsValid() &&
        Toolsets.ContainsByPredicate([&ToolName](const TSharedPtr<FJsonValue>& Value) {
            const TSharedPtr<FJsonObject>* Toolset = nullptr;
            FString Name;
            return Value.IsValid() && Value->TryGetObject(Toolset) && (*Toolset)->TryGetStringField(TEXT("name"), Name) &&
                   Name.Equals(ToolName, ESearchCase::IgnoreCase);
        });
    OnlyToolset = bToolsetName ? ToolName : OnlyToolset;
    if (!ToolName.IsEmpty() && !bToolsetName)
    {
        const TSharedPtr<FJsonObject> Tool = FindTool(Toolsets, ToolName);
        if (!Tool.IsValid())
        {
            Self->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("No registered toolset has a tool named '%s'. "
                "List the tools without toolName (query narrows them) and copy a name."), *ToolName), TEXT("EDITOR_TOOL_NOT_FOUND"));
            return true;
        }
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->Values = Tool->Values;
        Entry->SetStringField(TEXT("effect"), ToolClassName(ClassifyTool(ToolName, Tool, AnyAnnotated(Toolsets))));
        Result->SetObjectField(TEXT("tool"), Entry);
        Self->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Schema of %s"), *ToolName), Result);
        return true;
    }

    TArray<FString> Words;
    Query.ParseIntoArrayWS(Words);
    const bool bAnnotated = AnyAnnotated(Toolsets);
    TArray<TSharedPtr<FJsonValue>> ToolsetRows;
    TArray<TSharedPtr<FJsonValue>> ToolRows;
    int32 Matched = 0;
    for (const TSharedPtr<FJsonValue>& Value : Toolsets)
    {
        const TSharedPtr<FJsonObject>* Toolset = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Tools = nullptr;
        FString Name;
        if (!Value.IsValid() || !Value->TryGetObject(Toolset) || !(*Toolset)->TryGetStringField(TEXT("name"), Name) ||
            !(*Toolset)->TryGetArrayField(TEXT("tools"), Tools))
        {
            continue;
        }
        FString ToolsetDescription;
        (*Toolset)->TryGetStringField(TEXT("description"), ToolsetDescription);
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("name"), Name);
        Row->SetStringField(TEXT("description"), ToolsetDescription);
        Row->SetNumberField(TEXT("toolCount"), Tools->Num());
        ToolsetRows.Add(MakeShared<FJsonValueObject>(Row));
        if (!OnlyToolset.IsEmpty() && !Name.Equals(OnlyToolset, ESearchCase::IgnoreCase))
        {
            continue;
        }
        for (const TSharedPtr<FJsonValue>& ToolValue : *Tools)
        {
            const TSharedPtr<FJsonObject>* Tool = nullptr;
            FString ToolFull, Description;
            if (!ToolValue.IsValid() || !ToolValue->TryGetObject(Tool) || !(*Tool)->TryGetStringField(TEXT("name"), ToolFull))
            {
                continue;
            }
            (*Tool)->TryGetStringField(TEXT("description"), Description);
            if (!MatchesQuery(ToolFull, Description, Words) || ++Matched > Limit)
            {
                continue;
            }
            TSharedPtr<FJsonObject> ToolRow = MakeShared<FJsonObject>();
            ToolRow->SetStringField(TEXT("name"), ToolFull);
            ToolRow->SetStringField(TEXT("description"), Description.Left(240));
            ToolRow->SetStringField(TEXT("effect"), ToolClassName(ClassifyTool(ToolFull, *Tool, bAnnotated)));
            ToolRows.Add(MakeShared<FJsonValueObject>(ToolRow));
        }
    }
    Result->SetArrayField(TEXT("toolsets"), ToolsetRows);
    Result->SetArrayField(TEXT("tools"), ToolRows);
    Result->SetNumberField(TEXT("matchedTools"), Matched);
    Result->SetBoolField(TEXT("hasMore"), Matched > ToolRows.Num());
    Self->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%d toolsets; %d tools matched, %d listed"), ToolsetRows.Num(), Matched, ToolRows.Num()), Result);
    return true;
}
} // namespace McpEditorToolsets
