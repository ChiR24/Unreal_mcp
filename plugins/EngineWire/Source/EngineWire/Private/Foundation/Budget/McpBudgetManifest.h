// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// The project's budget manifest, enginewire.manifest.json beside the .uproject: the frame time, texture memory, texel
// density and platform caps the project holds itself to, as base budgets and per-platform overrides. The audits judge
// against it; a budget the manifest leaves out falls back to the engine's own figure where it has one (the project's
// fixed frame rate or 60 frames a second, r.Streaming.PoolSize, audit_materials' fourfold texel rule), and is otherwise
// not budgeted. Parse, Resolve and Serialize are pure (no editor, no file); McpBudgetManifestFile.cpp reads the project.
namespace McpBudgetManifest
{
/** One budget a manifest can hold: its JSON name, its range, and what it holds. */
struct FFieldSpec
{
    const TCHAR* Name;
    double Min;
    double Max;
    bool bInteger;
    bool bBool;
    const TCHAR* Meaning;
};

/** Every budget, in the order a manifest is written. */
const TArray<FFieldSpec>& Fields();
const FFieldSpec* FindField(const FString& Name);

/** The newest manifest version this plugin reads and writes. */
constexpr int32 Version = 1;

/** A set of budgets by field name (a bool budget as 0 or 1). */
using FBudgets = TMap<FString, double>;

struct FManifest
{
    FString DefaultPlatform;
    FBudgets Budgets;
    TMap<FString, FBudgets> Platforms;
};

/** One effective budget: its value and where it came from: manifest (the base budgets), platform (the platform's own
 *  override) or default, with From naming the engine figure or rule a default is. */
struct FValue
{
    double Value = 0.0;
    FString Source;
    FString From;
};

struct FResolved
{
    FString Platform; // empty: the base budgets
    TMap<FString, FValue> Values;

    const FValue* Find(const TCHAR* Field) const { return Values.Find(Field); }
};

/** A manifest from its JSON text. False with every problem found, each as "<where>: <what>" (budgets.frameTimeMs: ...),
 *  and Out left as far as it read: unknown keys, wrong types, out of range values, a newer version, a defaultPlatform
 *  the manifest does not list. */
bool Parse(const FString& Text, FManifest& Out, TArray<FString>& OutErrors);
bool FromJson(const TSharedPtr<FJsonObject>& Json, FManifest& Out, TArray<FString>& OutErrors);

/** The shortest decimal that reads back as Value, never in exponent form: 16.67, not 16.670000000000002 or 1e+03. */
FString ShortestNumber(double Value);

/** One budget value checked against its field: empty when it fits, else what is wrong with it. */
FString CheckValue(const FFieldSpec& Field, const TSharedPtr<FJsonValue>& Value, double& OutValue);

/** The manifest as JSON and as text (two-space indented, fields in Fields() order, platforms by name, numbers in their
 *  shortest exact form), the form Write keeps. */
TSharedRef<FJsonObject> ToJson(const FManifest& Manifest);
FString Serialize(const FManifest& Manifest);

/** The budgets for Platform (empty: the manifest's defaultPlatform, else the base budgets): the platform's overrides,
 *  then the base budgets, then Defaults. False with OutError when Platform is named and the manifest does not list it. */
bool Resolve(const FManifest& Manifest, const FString& Platform, const TMap<FString, FValue>& Defaults, FResolved& Out,
             FString& OutError);

/** The effective budgets as a reply object: {field: {value, source, from?}}, bools as true or false. */
TSharedRef<FJsonObject> ResolvedToJson(const FResolved& Resolved);

// McpBudgetManifestFile.cpp: the project's manifest.

/** <project>/enginewire.manifest.json, absolute. */
FString ProjectManifestPath();

/** The project's manifest as read now: whether it exists and parses, with its problems. Read fresh on every call, so an
 *  edit to the file applies to the next audit. */
struct FLoaded
{
    FString Path;
    bool bExists = false;
    bool bValid = true;
    TArray<FString> Errors;
    FManifest Manifest;
};
FLoaded LoadProjectManifest();

/** The engine's own figures a missing budget falls back to, read from the running editor. */
TMap<FString, FValue> EngineDefaults();

/** Manifest written to the project's file (whole, then moved over the old one); one that sets nothing removes the file.
 *  False with OutError. */
bool WriteProjectManifest(const FManifest& Manifest, FString& OutError);

/** The budgets an audit judges against: the project's manifest for Payload's platform (string field "platform"), over
 *  the engine defaults. False with OutCode BUDGET_MANIFEST_INVALID (the file does not parse: an audit never judges
 *  against a manifest it could not read) or PLATFORM_NOT_IN_MANIFEST, and OutMessage. */
ENGINEWIRE_API bool ResolveForRequest(const TSharedPtr<FJsonObject>& Payload, FResolved& Out, FString& OutCode, FString& OutMessage);
} // namespace McpBudgetManifest
