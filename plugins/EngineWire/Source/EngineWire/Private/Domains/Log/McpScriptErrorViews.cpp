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
    // The text told is that of one of its own sources, read from that source's own object: the first whose message and
    // cause name nothing outside its paths, by path or by bare name as they were looked up then (what a cause says was
    // destroyed is gone once garbage is collected). Another team's hit, or one whose names could not be looked up, never
    // decides what it is told.
    for (int32 Index = 0; Index < Error.Sources.Num() && Out.Told == INDEX_NONE; ++Index)
    {
        const FSaid& Said = Error.Sources[Index].Said;
        const FString Text = Said.Cause.IsValid() ? Said.Message + TEXT("\n") + Said.Cause->GetStringField(TEXT("detail")) : Said.Message;
        if (Out.Sources[Index] && McpLogReaders::ActiveMayShow(Text, McpLogReaders::ActiveNamedOf(Said.TextNamed)))
        {
            Out.Told = Index;
        }
    }
    if (Out.Told == INDEX_NONE)
    {
        return false;
    }
    // Of that hit's variables, each whose value names nothing outside its paths by a bare name (a path in one is judged
    // with the reply, as any path is).
    const FSaid& Told = Error.Sources[Out.Told].Said;
    if (!Told.Values.IsValid())
    {
        return true;
    }
    for (const auto& Variable : Told.Values->Values)
    {
        const FString Key(*Variable.Key);
        const TArray<FString>* Named = Told.ValuesNamed.Find(Key);
        if (Named && McpLogReaders::ActiveMayShow(FString(), McpLogReaders::ActiveNamedOf(*Named)))
        {
            Out.Values = Out.Values.IsValid() ? Out.Values : MakeShared<FJsonObject>();
            Out.Values->SetField(Key, Variable.Value);
        }
    }
    return true;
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
        const FSaid& Said = Error.Sources[View.Told].Said;
        OutMessages.Add(Said.Message);
        const FString Where = Error.NodeId.IsEmpty()
            ? FString::Printf(TEXT("in function %s of %s"), *Error.Function, *Error.BlueprintPath)
            : FString::Printf(TEXT("at node '%s' (nodeId %s) in %s of %s"), *Error.Node, *Error.NodeId, *Error.Graph,
                  *Error.BlueprintPath);
        const FString Times = bMore ? FString::Printf(TEXT(" (at least %dx: older hits in this window were not kept)"), FMath::Max(Hits, 1))
            : Hits > 1 ? FString::Printf(TEXT(" (%dx)"), Hits) : FString();
        const FString Why = Said.Cause.IsValid() ? TEXT(". ") + Said.Cause->GetStringField(TEXT("detail")) : FString();
        Lines.Add(FString::Printf(TEXT("Blueprint runtime error%s: %s, %s, on %s%s"), *Times, *Said.Message, *Where,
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
        const FSaid& Said = Error.Sources[View.Told].Said;
        TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
        Entry->SetStringField(TEXT("message"), Said.Message);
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
        if (View.Values.IsValid())
        {
            Entry->SetObjectField(TEXT("values"), View.Values);
        }
        if (Said.Cause.IsValid())
        {
            Entry->SetObjectField(TEXT("cause"), Said.Cause);
        }
        Out.Add(MakeShared<FJsonValueObject>(Entry));
    }
    return Out;
}
