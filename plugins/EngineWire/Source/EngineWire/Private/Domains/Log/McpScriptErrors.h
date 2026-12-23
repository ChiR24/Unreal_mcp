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
    // there, with only those hits counted and those objects named. Each such package keeps what its own first hit said
    // (FSaid: the engine's text, the object's variables, the cause), with the bare names each named looked up then, since
    // an object they name may be gone by the time a caller reads it; a hit whose names could not be looked up (a save or
    // garbage collection running) leaves them to the package's next hit. The caller is told the text of the first of its
    // own packages whose message and cause name nothing outside its prefixes, by path or by bare name, as a log line's
    // text is judged, and that hit's variables only when their bare names name nothing outside either. Another team's
    // Blueprint failing in the same Play is not this caller's error, and another team's hits of a shared one, what they
    // said included, are not its hits, nor do they push its own hits out of a window's count. A caller held to no path is
    // told every hit.

    // One line per error raised since a reading of FMcpLogHistory::Now(), with how often it fired in that window ("at
    // least" that often when some of the window's hits were not kept). OutMessages gets each told error's engine text
    // once, so the LogScript lines repeating it can be left out.
    TArray<FString> LinesSince(double SinceSeconds, TArray<FString>& OutMessages) const;

    // The session's errors, for runtime_report: node, graph, Blueprint, the objects that raised it, how often, and
    // the object's Blueprint variables at the first hit whose text the caller is told.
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

    // What one hit said, read from its object as it fired: the engine's text (its first line), the object's Blueprint
    // variables and why an Accessed None fired (McpScriptErrorCause), and what the bare names of the text and the cause's
    // detail, and of each variable's value, named then (McpLogReaders::NamedEach).
    struct FSaid
    {
        FString Message;
        TSharedPtr<FJsonObject> Values;
        TSharedPtr<FJsonObject> Cause;
        TArray<FString> TextNamed;
        TMap<FString, TArray<FString>> ValuesNamed; // by variable
    };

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
        // What its first hit said, or its next hit's while the names that one said could not be looked up.
        FSaid Said;
    };
    struct FNamedObject
    {
        FString Label;
        int32 Source = 0;
    };
    struct FError
    {
        FString BlueprintPath;
        FString Graph;
        FString Node;
        FString NodeId;
        FString Function;
        TArray<FSource> Sources;
        TArray<FNamedObject> Objects; // the first MaxObjectsNamed of each source, in the order they first raised it
        int32 HitsKept = 0;           // the times in its sources' Recent, at most MaxHitsKept
    };
    // What of an error the active caller is told (ActiveView).
    struct FView
    {
        TArray<bool> Sources; // which it may read
        int32 Count = 0;
        double GameSeconds = 0.0;
        TArray<FString> Objects;
        int32 Told = INDEX_NONE;        // the source whose text and cause it is told
        TSharedPtr<FJsonObject> Values; // and of that source's variables those whose values name nothing outside its paths
    };

    void OnScriptException(const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);
    void Record(FError& Error, const UObject* ActiveObject, const FFrame& StackFrame, const FBlueprintExceptionInfo& Info);
    // Read is asked for what the hit said when its source has nothing readable yet: its first hit, or a later one while
    // the names an earlier one said could not be looked up.
    static void AddHit(FError& Error, const FString& Package, const FString& Label, double GameSeconds, TFunctionRef<FSaid()> Read);
    // What a hit said, with what its bare names name, for no caller in particular, looked up while those objects are in
    // memory: an actor the cause says was destroyed is gone after the next garbage collection, and a name looked up again
    // then found nothing and was told.
    static FSaid MakeSaid(const FString& Message, const TSharedPtr<FJsonObject>& Values, const TSharedPtr<FJsonObject>& Cause);
    // Whether the names Text holds could not be looked up when it was read.
    static bool IsUnread(const FSaid& Text);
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
