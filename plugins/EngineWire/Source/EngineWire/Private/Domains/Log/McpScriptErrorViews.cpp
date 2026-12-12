// What the active caller is told of the Blueprint runtime errors FMcpScriptErrors recorded: the warnings and findings a
// reply quotes (LinesSince) and runtime_report's list (ToJson), each held to the caller's own hits, objects and names.

#include "Domains/Log/McpScriptErrors.h"

#include "Domains/Log/McpLogReaders.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/McpCapabilityPrincipal.h"

bool FMcpScriptErrors::ActiveView(const FError& Error, FView& Out)
{
    if (!McpCapabilityPrincipal::ActiveRequestPermitsReference(Error.BlueprintPath))
    {
        return false;
    }
    for (const FSource& Source : Error.Sources)
    {
        const bool bReads = McpCapabilityPrincipal::ActiveRequestPermitsReference(Source.Package);
        Out.Sources.Add(bReads);
        Out.GameSeconds = bReads && Out.Count == 0 ? Source.GameSeconds : Out.GameSeconds;
        Out.Count += bReads ? Source.Count : 0;
    }
    if (Out.Count == 0)
    {
        return false; // no hit of its own
    }
    for (const FNamedObject& Object : Error.Objects)
    {
        if (Out.Sources[Object.Source] && Out.Objects.Num() < MaxObjectsNamed) Out.Objects.AddUnique(Object.Label);
    }
    Out.bFirst = Out.Sources[0];
    // A Blueprint builds its message at run time from whatever it reads, so the text is judged too, by its bare names as
    // they were looked up when it was recorded: what the cause says was destroyed is gone once garbage is collected.
    const bool bCause = Out.bFirst && Error.Cause.IsValid();
    const FString Told = bCause ? Error.Message + TEXT("\n") + Error.Cause->GetStringField(TEXT("detail")) : Error.Message;
    TArray<FString> Named = Error.MessageNamed;
    if (bCause)
    {
        Named.Append(Error.CauseNamed);
    }
    return McpLogReaders::ActiveMayShow(Told, McpLogReaders::ActiveNamedOf(Named));
}

// Each source the caller reads keeps its own newest hit times, so its count is its own; a window older than a time its
// source dropped may have held more of them.
int32 FMcpScriptErrors::HitsSince(const FError& Error, const FView& View, double SinceSeconds, bool& bOutMore)
{
    int32 Hits = 0;
    bOutMore = false;
    for (int32 Source = 0; Source < Error.Sources.Num(); ++Source)
    {
        const FSource& From = Error.Sources[Source];
        if (!View.Sources[Source])
        {
            continue;
        }
        for (int32 Index = From.Recent.Num() - 1; Index >= 0 && From.Recent[Index] >= SinceSeconds; --Index)
        {
            ++Hits;
        }
        bOutMore |= From.Dropped >= SinceSeconds;
    }
    return Hits;
}

TArray<FString> FMcpScriptErrors::LinesSince(double SinceSeconds, TArray<FString>& OutMessages) const
{
    TArray<FString> Lines;
    for (const FError& Error : Errors)
    {
        FView View;
        if (!ActiveView(Error, View))
        {
            continue;
        }
        bool bMore = false;
        const int32 Hits = HitsSince(Error, View, SinceSeconds, bMore);
        if (Hits == 0 && !bMore)
        {
            continue;
        }
        OutMessages.Add(Error.Message);
        const FString Where = Error.NodeId.IsEmpty()
            ? FString::Printf(TEXT("in function %s of %s"), *Error.Function, *Error.BlueprintPath)
            : FString::Printf(TEXT("at node '%s' (nodeId %s) in %s of %s"), *Error.Node, *Error.NodeId, *Error.Graph,
                  *Error.BlueprintPath);
        const FString Times = bMore ? FString::Printf(TEXT(" (at least %dx: older hits in this window were not kept)"), FMath::Max(Hits, 1))
            : Hits > 1 ? FString::Printf(TEXT(" (%dx)"), Hits) : FString();
        const FString Why = View.bFirst && Error.Cause.IsValid() ? TEXT(". ") + Error.Cause->GetStringField(TEXT("detail")) : FString();
        Lines.Add(FString::Printf(TEXT("Blueprint runtime error%s: %s, %s, on %s%s"), *Times, *Error.Message, *Where,
            *FString::Join(View.Objects, TEXT(", ")), *Why));
    }
    if (const int32 More = Unkept())
    {
        Lines.Add(FString::Printf(TEXT("%d more distinct Blueprint runtime error(s) this session, past the first %d described."), More, MaxErrors));
    }
    return Lines;
}

int32 FMcpScriptErrors::Unkept() const
{
    int32 Count = 0;
    for (const TPair<TPair<FObjectKey, int32>, FUnkept>& Each : UnkeptAt)
    {
        if (!McpCapabilityPrincipal::ActiveRequestPermitsReference(Each.Value.BlueprintPath))
        {
            continue;
        }
        for (const FString& Package : Each.Value.Packages)
        {
            if (McpCapabilityPrincipal::ActiveRequestPermitsReference(Package))
            {
                ++Count;
                break;
            }
        }
    }
    return Count;
}

TArray<TSharedPtr<FJsonValue>> FMcpScriptErrors::ToJson() const
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FError& Error : Errors)
    {
        FView View;
        if (!ActiveView(Error, View))
        {
            continue;
        }
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("message"), Error.Message);
        Entry->SetStringField(TEXT("blueprintPath"), Error.BlueprintPath);
        if (Error.NodeId.IsEmpty())
        {
            Entry->SetStringField(TEXT("function"), Error.Function);
        }
        else
        {
            Entry->SetStringField(TEXT("graph"), Error.Graph);
            Entry->SetStringField(TEXT("node"), Error.Node);
            Entry->SetStringField(TEXT("nodeId"), Error.NodeId);
        }
        Entry->SetArrayField(TEXT("objects"), McpHandlerUtils::ToJsonStringArray(View.Objects));
        Entry->SetNumberField(TEXT("count"), View.Count);
        Entry->SetNumberField(TEXT("firstGameSeconds"), View.GameSeconds);
        if (View.bFirst && Error.Values.IsValid())
        {
            Entry->SetObjectField(TEXT("values"), Error.Values);
        }
        if (View.bFirst && Error.Cause.IsValid())
        {
            Entry->SetObjectField(TEXT("cause"), Error.Cause);
        }
        Out.Add(MakeShared<FJsonValueObject>(Entry));
    }
    return Out;
}
