#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "UObject/ObjectKey.h"

struct FFrame;
struct FBlueprintExceptionInfo;

// Blueprint runtime errors raised while a game plays in the editor (an Accessed None, an infinite loop), each read
// back to the node, graph and Blueprint that raised it. The log names only the script function and a byte offset,
// and from UE 5.8 only once per object, so a frame step or motion read could not say which node to fix or how often.
// The list holds the current play session, or the last one until the next play starts.
class FMcpScriptErrors
{
public:
    static FMcpScriptErrors& Get();

    void Watch(bool bOn);

    // Both reads give the active caller only what it may read of each error. Each hit keeps the package of the object
    // that raised it (McpCapabilityPrincipal::PackageCountedFor): a caller held to paths is told of an error whose
    // Blueprint lies inside its prefixes (or is the engine's own) and at least one of whose hits was raised by an object
    // there, with only those hits counted and those objects named; the variables and cause read from the first hit's
    // object only when that hit is one of them. Its message, and the cause when told, must name nothing outside its
    // prefixes, by path or by bare name (McpLogReaders::NamedNow), as a log line's text is judged. Another team's
    // Blueprint failing in the same Play is not this caller's error, and another team's hits of a shared one are not
    // its hits. A caller held to no path is told every hit.

    // One line per error raised since a reading of FMcpLogHistory::Now(), with how often it fired in that window.
    // OutMessages gets each told error's engine text once, so the LogScript lines repeating it can be left out.
    TArray<FString> LinesSince(double SinceSeconds, TArray<FString>& OutMessages) const;

    // The session's errors, for runtime_report: node, graph, Blueprint, the objects that raised it, how often, and
    // the object's Blueprint variables at the first hit.
    TArray<TSharedPtr<FJsonValue>> ToJson() const;

private:
    friend class FMcpPathGateLogReachTest;

    // A package objects that raised an error count as, with its hits: the first hit's first.
    struct FSource
    {
        FString Package;
        int32 Count = 0;
        double GameSeconds = 0.0; // of its first hit
        int32 Named = 0;          // its objects in FError::Objects
    };
    struct FHit
    {
        double Seconds = 0.0; // FMcpLogHistory::Now()
        int32 Source = 0;
    };
    struct FNamedObject
    {
        FString Label;
        int32 Source = 0;
    };
    struct FError
    {
        FString Message;
        FString BlueprintPath;
        FString Graph;
        FString Node;
        FString NodeId;
        FString Function;
        TArray<FSource> Sources;
        TArray<FNamedObject> Objects; // the first MaxObjectsNamed of each source, in the order they first raised it
        TArray<FHit> Hits;       // the newest 512-1023
        // The first hit's object's Blueprint variables, and why an Accessed None fired (McpScriptErrorCause), read then.
        TSharedPtr<FJsonObject> Values;
        TSharedPtr<FJsonObject> Cause;
    };
    // What of an error the active caller is told (ActiveView).
    struct FView
    {
        TArray<bool> Sources; // which it may read
        int32 Count = 0;
        double GameSeconds = 0.0;
        TArray<FString> Objects;
        bool bFirst = false; // the first hit is one of them: its object's values and cause are told
    };

    void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);
    void Record(FError& Error, const UObject* ActiveObject);
    static void AddHit(FError& Error, const FString& Package, const FString& Label, double GameSeconds);
    static bool ActiveView(const FError& Error, FView& Out);

    TArray<FError> Errors;
    TMap<TPair<FObjectKey, int32>, int32> ByCodeLocation;
    FDelegateHandle ExceptionHandle;
    FDelegateHandle BeginPieHandle;
};
