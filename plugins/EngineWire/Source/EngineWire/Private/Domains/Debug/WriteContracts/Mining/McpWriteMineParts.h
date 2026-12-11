// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "Domains/Debug/WriteContracts/Mining/McpWriteMine.h"

// The pieces the candidate kinds share (McpWriteMineCandidates.cpp, McpWriteMineRelations.cpp).
namespace McpWriteContracts::Mining
{
constexpr int32 MinSamples = 3;

/** A capability's samples by scope path. */
using FScopes = TMap<FString, TArray<FStoredSample>>;

struct FVars
{
    TArray<FString> In;
    TArray<FString> Derived;
    TArray<TPair<FString, FString>> State; // object key, variable inside it
};

/** A value as one comparable text (s:, d:, b:, n:). */
FString TextOf(const TSharedPtr<FJsonValue>& Value);
/** The chance of matching by coincidence: the product of each sample's request value frequency. */
double FrequencyChance(const TArray<FString>& Texts);
/** False on the first sample the contract breaks; Applicable lists where it held (at least MinSamples). */
bool HeldEverywhere(const FContract& Contract, const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable);
FContract Make(const FString& Scope, const TCHAR* Kind, const FString& Var);
/** Adds Contract to Out when Chance is below Alpha. */
void Keep(FContract Contract, int32 Samples, double Chance, double Alpha, TArray<FContract>& Out);

/** State values that read a request value back (McpWriteMineRelations.cpp). */
void Equalities(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out);
/** A reference an object holds that another object the call names holds too (McpWriteMineRelations.cpp). */
void Carries(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out);
/** Counts and amounts that follow a request size, a request number or the value before the call. */
void Linears(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out);

/** Object paths whose shape over the request values holds in every sample (McpWriteMineShapes.cpp). */
void Shapes(const FString& Scope, const TArray<const FStoredSample*>& Samples, const FVars& Vars, double Alpha, TArray<FContract>& Out);

/** Whether two bound objects lie in one package (an asset and its subobjects, a level and its actors) in Sample. */
bool OnePackage(const FStoredSample& Sample, const FString& KeyA, const FString& KeyB);
/** The object variables another, simpler variable names the same object as in every sample they name one. */
/** An equality between two references to objects of one package: the asset's own structure, not a postcondition. */
bool SamePackageReference(const FContract& Contract, const TArray<const FStoredSample*>& Samples);

/** The contracts that restate another's claim over one property of one object reached from a longer name. */
TBitArray<> SameObjectTwice(const TArray<FContract>& Contracts, const TArray<const FStoredSample*>& Samples);

TSet<FString> Aliases(const TArray<const FStoredSample*>& Samples);

/** The scope's categorical request fields, and a contract's domain over them (McpWriteMineDomain.cpp). */
TArray<FString> Categorical(const TArray<const FStoredSample*>& Samples);
/** The conditions a scope's samples are split on (McpWriteMineDomain.cpp): a field sent, sent as a value, or a list
 *  empty before the call. */
void Guards(const TArray<const FStoredSample*>& Samples, TArray<TPair<FString, TSharedPtr<FJsonValue>>>& Out);
void AssignDomain(const TArray<FString>& Fields, const TArray<const FStoredSample*>& Samples, FContract& Contract);
/** Whether every list Sub reads by position held one number of elements over the samples. */
bool FixedPositions(const TArray<const FStoredSample*>& Applicable, const FString& Key, const FString& Sub);
/** Whether Sample sent Field (present and not null). */
bool SentField(const FStoredSample& Sample, const FString& Field);
/** A constant's guard from what the holding calls met and the exceptions sent (McpWriteMineDomain.cpp): a list every
 *  holding call found empty, and the request fields that tell apart the exceptions that met it too. */
bool StateAndRequest(FContract& Contract, const TArray<const FStoredSample*>& Held, const TArray<const FStoredSample*>& Broken,
                     const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable);
/** Every list count the samples read before the call, under objects that were there or not (McpWriteMineDomain.cpp). */
TSet<FString> ListsBefore(const TArray<const FStoredSample*>& Samples);
/** A few exceptions that all sent a choice at values no holding call sent it at lie outside the claim's domain:
 *  Applicable gets the samples it holds on, and Contract.Apart that choice. */
bool OutsideDomain(FContract& Contract, const TArray<const FStoredSample*>& Held, const TArray<const FStoredSample*>& Broken,
                   const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable);
/** Guards a constant some samples break by the field exactly those left out, or by a list every holding call found
 *  empty and the request fields that tell the rest apart (McpWriteMineRelations.cpp); Applicable gets where it holds. */
bool Explain(FContract& Contract, const TArray<const FStoredSample*>& Samples, TArray<const FStoredSample*>& Applicable);

/** Whether a class's value at Sub lies under a transient property, by the live class layout (McpWriteTransient.cpp). */
bool IsTransientState(const FString& ClassKey, const FString& Sub);
/** Whether Sub lies inside another object the walk reached from Key's (a parent panel, a child widget). */
bool InsideInner(const FStoredSample& Sample, const FString& Key, const FString& Sub);
/** The default of Sub inside the innermost object the walk reached on its way (its native class's), if any. */
const TSharedPtr<FJsonValue>* InnerDefault(const FStoredSample& Sample, const FString& Key, const FString& Sub);
/** Removes Values' transient entries. */
void DropTransient(const FString& ClassKey, FFlat& Values, const FFlat* Defaults = nullptr);

/** The request fields that named an object the call made (a request name nothing answered to before the call):
 *  names the caller made up, left out of a sample's signature (McpWriteMineLoad.cpp). */
TSet<FString> MadeUpNames(const FStoredSample& Sample);
/** A sample's request values (in. and @env/ fields) but MadeUp, as one hash: FStoredSample::Signature. */
uint32 SignatureOf(const FFlat& Vars, const TSet<FString>& MadeUp);

/** Whether a call moved one value of an object it names (McpWriteMineCandidates.cpp): Yes where it read otherwise
 *  before or the call made the object, No where it read the same before, Unknown where the trace did not keep it. */
enum class EMoved : uint8
{
    Yes,
    No,
    Unknown,
};
EMoved Moved(const FStoredSample& Sample, const FString& Key, const FString& Sub, const TSharedPtr<FJsonValue>& Value);

/** A trace's stored values into Out, each one masked as a credential left out and named in Masked (when given). */
void ReadFlat(const TSharedPtr<FJsonObject>& Object, FFlat& Out, TSet<FString>* Masked = nullptr);
/** The class defaults of classes.jsonl, keyed as the traces name them. */
void LoadClasses(const FString& File, TMap<FString, FFlat>& Out);
/** Whether every run Options names (runs, excludeRuns, evaluateRuns) is one of Runs: a misspelt one would mine another
 *  set than the one asked for and replace the project's contracts with it. */
bool RunsNamedExist(const TArray<FString>& Runs, const FMineOptions& Options, FString& OutError);
/** Reads one run's traces into Out by capability and scope (McpWriteMineLoad.cpp): false, with OutError, when a trace
 *  file of the run could not be read. */
bool LoadRun(const FString& Run, const FString& Dir, const TMap<FString, FFlat>& Classes, const FMineOptions& Options,
             TMap<FString, FScopes>& Out, FMineReport& Report, FString& OutError);
/** Whether a not-sent guard (Guard with a null GuardValue, fields joined by GuardSeparator) names the request value Other
 *  or a field of its request object. */
bool NotSentCovers(const FString& Guard, const TSharedPtr<FJsonValue>& Value, const FString& Other);
/** Whether another claim of All says what C says (MineCapability drops C then). */
bool Implied(const FContract& C, const TArray<FContract>& All);
/** Whether a line recorded before BindRule 3 bound the object stored under ClassKey at Path by a value (Value, as sent)
 *  that is only its class's default label: no path, not the object's own name, but its class's name (Default__Actor
 *  read "Actor"). The rule now binds no object there (ActorNamed). */
bool BoundByClassLabel(const FString& Value, const FString& ClassKey, const FString& Path);
/** Sets aside an older rule's readings of a variable in each capability where any of them was set aside. */
void DropCensored(TMap<FString, FScopes>& ByCapability);
/** Judges the held-out samples with the mined contracts (McpWriteMineEvaluate.cpp). */
void Evaluate(const TMap<FString, FScopes>& HeldOut, const TMap<FString, TArray<FContract>>& Mined, FEvaluation& Out);
} // namespace McpWriteContracts::Mining

namespace McpWriteContracts
{
/** Mines one capability's scopes (McpWriteMine.cpp), split on each condition of Mining::Guards, keeping at most
 *  Options.MaxPerCapability claims shared among the scopes in turn. */
void MineCapability(const Mining::FScopes& Scopes, const FMineOptions& Options, TArray<FContract>& Out);
} // namespace McpWriteContracts
