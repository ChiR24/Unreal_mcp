// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonValue.h"
#include "Foundation/Datalog/McpDatalog.h"

class AActor;
class UMaterialInterface;
class UPrimitiveComponent;

// audit_placement's content kinds read as facts for rule set content (Resources/Rules/content.dl), and what their
// sentences name: the parts by index, the materials by id, the pushes out of what a body starts inside.
namespace McpContentAudit
{
struct FContentRead
{
    struct FActor
    {
        const AActor* Actor = nullptr;
        TArray<const UPrimitiveComponent*> Parts; // every primitive component, p in this order
        TArray<TSharedPtr<FJsonValue>> Usage;     // McpMissingMaterialUsage's rows, k in this order
    };
    struct FPush
    {
        double Distance = 0.0;
        FString Other; // the owner of what the body starts inside
    };
    McpDatalog::FFactSet Facts;
    TArray<FActor> Actors; // a in this order
    TArray<const UMaterialInterface*> Materials;
    TMap<const UMaterialInterface*, int32> MaterialIds;
    TMap<TTuple<int32, int32, int32>, FPush> Pushes;

    /** Materials' id, its facts exported the first time it is seen. */
    int32 Material(const UMaterialInterface* Material);
};

/** Exports what Actor (number A) shows broken once it plays, before any sweep: how each drawn part simulates and
 *  collides, what drives each skeletal mesh, and each static mesh's share of inverted UVs (McpContentAuditBroken.cpp). */
void ReadBroken(const AActor& Actor, int32 A, FContentRead& Read);
/** The second pass: the fall sweep under part P of actor A and the overlaps it starts in, as facts. */
void Sweep(int32 A, int32 P, FContentRead& Read, TArray<McpDatalog::FFact>& Out);
/** The sentence for a broken kind of part Part, with the push out of what it starts inside for penetration. */
FString BrokenSentence(const FString& Kind, const UPrimitiveComponent& Part, const FContentRead::FPush* Push);
/** Part's size in cm, as each content kind measures it. */
double PartSize(const UPrimitiveComponent* Part);
} // namespace McpContentAudit
