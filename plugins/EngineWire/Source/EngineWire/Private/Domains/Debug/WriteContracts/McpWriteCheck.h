// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Debug/WriteContracts/McpWriteContractsTypes.h"

// A mined contract and how one is judged (McpWriteContract.cpp), and the contracts a capability has (McpWriteCheck.cpp:
// the plugin's Resources/WriteContracts/contracts.json, then the project's Saved/MCP/WriteContracts/contracts.json,
// which replaces the plugin's list for each capability it names).
namespace McpWriteContracts
{
/** The items of a list read one by one ([0] to [15]); a family contract ([*]) reads these. */
constexpr int32 MaxFamily = 16;

/** One likely invariant of a capability's scope, as Daikon reports one: a relation over its variables that held in
 *  Samples observed runs, with Chance the probability it held in all of them by coincidence. Kinds:
 *  equal    Var (a state variable) reads back what the request variable Other sent (McpExecuteVerify::Compare);
 *  const    Var reads Value (a state variable of an object, never its class's default, or a derived count);
 *  nonNull  Var names an object;
 *  allNonNull every element of the family Var (its index written [*]) names an object;
 *  linear   Var = A * Other + B (counts and amounts: a size, a count of touched rows, a value before the call);
 *  shape    the object path Var holds (or @<key>/@path, the bound object's own) has the shape Value, written over the
 *           request variables in Alternatives (McpWriteShape.cpp).
 *  Guard (a request variable) limits it to calls that send it, send it as GuardValue, or (GuardValue null) do not send
 *  it (Daikon's splitting, both branches); AndGuard, read the same way, narrows it to calls that meet both. */
struct FContract
{
    FString Scope;
    FString Kind;
    FString Var;
    FString Other;
    TSharedPtr<FJsonValue> Value;
    double A = 1.0;
    double B = 0.0;
    FString Guard;
    TSharedPtr<FJsonValue> GuardValue;
    FString AndGuard;
    TSharedPtr<FJsonValue> AndGuardValue;
    /** equal: the request variables that read the same as Other in every observed run (Daikon's equality set); any of
     *  them read back holds, since the runs cannot tell which one the state follows. */
    TArray<FString> Alternatives;
    /** The request's categorical fields (a choice of a few values, sent over and over) and the values the observed runs
     *  sent them with, null for not sent: a call that sends one outside them is outside what was observed, not judged. */
    TArray<TPair<FString, TArray<TSharedPtr<FJsonValue>>>> Domain;
    /** Mining only, never saved: the categorical field whose values set the claim's known exceptions apart
     *  (Mining::OutsideDomain), kept in Domain whatever else ranks above it. */
    FString Apart;
    /** A claim that is no relation (const, nonNull, allNonNull) holds of the request fields its runs sent: bSent says
     *  Sent was mined, Sent names each top-level field (in.x, root.in.x) some supporting run sent. A call that sends
     *  another field is a request of a shape never observed, and a constant says nothing of it. */
    bool bSent = false;
    TArray<FString> Sent;
    /** The reply shapes the claim was observed on (RepliedOf): bReplied says Replied was mined, Replied names each
     *  top-level reply field, each top-level reply flag with its value, and a journal that read nothing touched, that
     *  some supporting run answered with. A call answered another way (alreadyExisted true, nothing touched) took a
     *  branch of the handler none of them took, and no claim of any kind says anything of it. Contracts mined before
     *  this have no Replied and judge every reply. */
    bool bReplied = false;
    TArray<FString> Replied;
    int32 Samples = 0;
    double Chance = 1.0;
};

enum class EHolds : uint8
{
    Yes,
    No,
    NotApplicable, // the guard is false, a variable is missing, or the object is not there to read
};

/** A sample's variable by name (null when it has none): a whole map, or the miner's view of a stored trace. */
using FGetVar = TFunctionRef<const TSharedPtr<FJsonValue>*(const FString&)>;

/** The request values a shape writes as names: Name's text and, for a path, its own name (Name~). */
void ShapeParts(const FString& Name, const TSharedPtr<FJsonValue>& Value, TArray<TPair<FString, FString>>& Out);
/** Path with each part written {name} (longest first) and each run of digits #; OutUsed gets the names it used. */
FString ShapeOf(const FString& Path, TArray<TPair<FString, FString>> Parts, TSet<FString>* OutUsed = nullptr);

/** The top-level request fields a sample's variables sent, as the @sent variable: in.x and root.in.x names, sorted. */
TSharedRef<FJsonValue> SentOf(const TMap<FString, TSharedPtr<FJsonValue>>& Vars);
inline constexpr const TCHAR* SentVar = TEXT("@sent");
/** The reply's shape as a sample's @replied variable (InDomain): its top-level fields, sorted, a top-level flag written
 *  with its value (out.alreadyExisted=true), and QuietReply when the journal counted nothing touched. The root's reply
 *  is each element scope's too. A trace without journal counts (@touch/...) has no QuietReply either way. */
TSharedRef<FJsonValue> RepliedOf(const TMap<FString, TSharedPtr<FJsonValue>>& Vars);
/** Adds one supporting call's @replied (Shape, null for none) to Contract.Replied, kept sorted. A support read from
 *  traces with no reply keeps none (bReplied false), and judges every reply as before. */
void ObserveReplied(const TSharedPtr<FJsonValue>* Shape, FContract& Contract);
inline constexpr const TCHAR* RepliedVar = TEXT("@replied");
inline constexpr const TCHAR* QuietReply = TEXT("@touch/none");
/** The editor settings a call met, one console variable each (@env/<name>), as the project, its ini files, the command
 *  line or the console set them: read before the call, a condition of a rule and never a rule of their own. */
inline constexpr const TCHAR* EnvPrefix = TEXT("@env/");
/** How many settings a call's @env read holds; a call without it was recorded before settings were read. */
inline constexpr const TCHAR* EnvRead = TEXT("@env/#");

/** Whether the call's request lies in Contract's observed domain (McpWriteDomain.cpp). */
bool InDomain(const FContract& Contract, FGetVar Vars);
void DomainToJson(const FContract& Contract, const TSharedPtr<FJsonObject>& Out);
void DomainFromJson(const TSharedPtr<FJsonObject>& Object, FContract& Out);

/** Whether a call meets one condition of a guard: Var sent (Value invalid), sent as Value, or not sent (Value null). A
 *  list's count before the call (<key>/pre/<path>#) reads 0 too where the reference that would hold the list read None
 *  before (a widget tree with no root yet holds no slots). */
bool ConditionHolds(const FString& Var, const TSharedPtr<FJsonValue>& Value, FGetVar Vars);
/** A not-sent condition may name several fields (Var joined with GuardSeparator): it holds where none is sent. */
inline constexpr const TCHAR* GuardSeparator = TEXT(", ");
TArray<FString> GuardNames(const FString& Var);

/** Whether Contract holds over one sample's variables; OutActual is what Var read (No only). */
EHolds HoldsWith(const FContract& Contract, FGetVar Vars, TSharedPtr<FJsonValue>* OutActual = nullptr);
EHolds Holds(const FContract& Contract, const FFlat& Vars, TSharedPtr<FJsonValue>* OutActual = nullptr);

TSharedPtr<FJsonObject> ContractToJson(const FContract& Contract);
bool ContractFromJson(const TSharedPtr<FJsonObject>& Object, FContract& Out);

/** One sentence saying what Contract states, for a reply and for describe. */
FString DescribeContract(const FContract& Contract);

/** The contracts Capability has (none: empty). */
const TArray<FContract>& ContractsOf(const FString& Capability);
bool HasContracts(const FString& Capability);
/** Whether a contract of Capability reads the state before the call (@<key>/pre/...). */
bool NeedsPre(const FString& Capability);

/** Judges Capability's contracts over the scopes of one call: false when one broke, with a row per broken contract
 *  and OutMessage naming the first. */
bool Judge(const FString& Capability, const TArray<FScopeRead>& Scopes, TArray<TSharedPtr<FJsonValue>>& OutViolations, FString& OutMessage);

/** Every capability with contracts and how many, from the plugin's file and the project's. */
void ContractCounts(TMap<FString, int32>& OutCounts);

/** The project's contracts file. */
FString ProjectContractsFile();
} // namespace McpWriteContracts
