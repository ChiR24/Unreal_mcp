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
    // prefixes, by path or by bare name, as a log line's text is judged; the bare names are looked up when the error is
    // recorded (KeepNames), since an object they name may be gone by the time a caller reads it. Another team's
    // Blueprint failing in the same Play is not this caller's error, and another team's hits of a shared one are not
    // its hits, nor do they push its own hits out of a window's count. A caller held to no path is told every hit.

    // One line per error raised since a reading of FMcpLogHistory::Now(), with how often it fired in that window ("at
    // least" that often when some of the window's hits were not kept). OutMessages gets each told error's engine text
    // once, so the LogScript lines repeating it can be left out.
    TArray<FString> LinesSince(double SinceSeconds, TArray<FString>& OutMessages) const;

    // The session's errors, for runtime_report: node, graph, Blueprint, the objects that raised it, how often, and
    // the object's Blueprint variables at the first hit.
    TArray<TSharedPtr<FJsonValue>> ToJson() const;

    // Distinct errors of the session past the ones described (MaxErrors), counted but not described: of a caller held to
    // paths, only those whose Blueprint lies inside its prefixes and that an object there raised.
    int32 Unkept() const;

private:
    friend class FMcpPathGateLogReachTest;
    friend class FMcpPathGateScriptErrorsTest;

    static constexpr int32 MaxErrors = 64; // distinct errors a session describes
    static constexpr int32 MaxObjectsNamed = 3;
    // Hit times one error keeps across its sources. A source keeps the newest of its own hits, and past this the source
    // keeping the most drops its oldest half: one level's flood of hits gives up its own, never a quieter level's few.
    static constexpr int32 MaxHitsKept = 1024;

    // A package objects that raised an error count as, with its hits: the first hit's first.
    struct FSource
    {
        FString Package;
        int32 Count = 0;
        double GameSeconds = 0.0; // of its first hit
        int32 Named = 0;          // its objects in FError::Objects
        TArray<double> Recent;    // FMcpLogHistory::Now() of its newest hits, oldest first
        // FMcpLogHistory::Now() of the newest hit dropped from Recent; before any was, below every window's start (a
        // window can start before the editor did: the last minute, read in its first seconds).
        double Dropped = TNumericLimits<double>::Lowest();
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
        int32 HitsKept = 0;           // the times in its sources' Recent, at most MaxHitsKept
        // The first hit's object's Blueprint variables, and why an Accessed None fired (McpScriptErrorCause), read then.
        TSharedPtr<FJsonObject> Values;
        TSharedPtr<FJsonObject> Cause;
        // What the bare names of Message and of the cause's detail named when it was recorded (McpLogReaders::NamedEach).
        TArray<FString> MessageNamed;
        TArray<FString> CauseNamed;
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
    // Looks up what Message and the cause's detail name by a bare name, for no caller in particular, while those objects
    // are in memory: an actor the cause says was destroyed is gone after the next garbage collection, and a name looked
    // up again then found nothing and was told.
    static void KeepNames(FError& Error);
    static bool ActiveView(const FError& Error, FView& Out);
    // The active caller's hits of Error since SinceSeconds, and whether some of them were not kept (bOutMore).
    static int32 HitsSince(const FError& Error, const FView& View, double SinceSeconds, bool& bOutMore);

    TArray<FError> Errors;
    TMap<TPair<FObjectKey, int32>, int32> ByCodeLocation;
    // An error past MaxErrors: its Blueprint and the packages of the objects that raised it (PackageCountedFor).
    struct FUnkept
    {
        FString BlueprintPath;
        TSet<FString> Packages;
    };
    TMap<TPair<FObjectKey, int32>, FUnkept> UnkeptAt;
    FDelegateHandle ExceptionHandle;
    FDelegateHandle BeginPieHandle;
};
