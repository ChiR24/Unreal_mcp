// Copyright (c) 2025 EngineWire Contributors
//
// audit_budgets' texture checks (McpPerfBudgets.h), over the textures the loaded level's materials load: their memory at
// every mip and their largest side, as the editor has built them for the running platform. A texture with no built data
// has neither, so it is counted as not built, never as zero.

#include "Domains/Performance/Manifest/McpPerfBudgets.h"
#include "Domains/Performance/Manifest/McpPerfBudgetLevel.h"

#include "Components/PrimitiveComponent.h"
#include "Engine/Texture.h"
#include "Foundation/Budget/McpBudgetManifest.h"
#include "Foundation/BridgeHelpers/Assets/McpTextureBuilds.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Materials/MaterialInterface.h"

namespace McpPerfBudgets
{
namespace
{
constexpr double BytesPerMB = 1024.0 * 1024.0;

struct FEntry
{
    const UTexture* Texture;
    const AActor* Actor;
    double Bytes;
    int32 Width;
    int32 Height;
};

TSharedPtr<FJsonValue> EntryJson(const FEntry& Entry)
{
    TSharedPtr<FJsonObject> Json = MakeShared<FJsonObject>();
    Json->SetStringField(TEXT("texture"), Entry.Texture->GetPathName());
    Json->SetNumberField(TEXT("width"), Entry.Width);
    Json->SetNumberField(TEXT("height"), Entry.Height);
    Json->SetNumberField(TEXT("sizeMB"), McpRoundTo(Entry.Bytes / BytesPerMB, 100.0));
    Json->SetStringField(TEXT("usedBy"), McpActorRef(Entry.Actor));
    return MakeShared<FJsonValueObject>(Json);
}

// Each row counts what it judged and what it could not; with nothing built to judge it is not measured. With some of
// them built it is measured, and unmeasured too: over stands, within would claim what nobody looked at (budgets.dl).
bool Counted(FBudgetRead& Read, const TSharedPtr<FJsonObject>& Row, int32 Judged, int32 NotBuilt)
{
    Row->SetNumberField(TEXT("textures"), Judged);
    Row->SetNumberField(TEXT("notBuilt"), NotBuilt);
    if (Judged == 0 && NotBuilt > 0)
    {
        NotMeasured(Read, Row, FString::Printf(TEXT("none of the %d textures the level loads has data built for this platform (an "
                                              "editor running without rendering builds none)"),
                                         NotBuilt));
        return false;
    }
    if (NotBuilt > 0)
    {
        NotMeasured(Read, Row, FString::Printf(TEXT("%d of the %d textures the level loads have no data built for this platform, so what they add is not in measured"),
                                               NotBuilt, Judged + NotBuilt));
    }
    return true;
}
} // namespace

void AuditTextures(FBudgetRead& Read, UWorld* World, const McpBudgetManifest::FResolved& Budgets, TSharedPtr<FJsonObject>* OutMemory,
                   TSharedPtr<FJsonObject>* OutSize)
{
    // Each texture the level's primitives load: what their materials' expressions reference, with the textures their
    // instances' parameters put in place of those. The engine reads the same list when it cooks a primitive's streaming
    // data; it needs no compiled shaders, where the shader maps' used-texture lists are empty until the shaders build.
    // The first actor drawing each texture is kept to name it.
    TMap<const UTexture*, const AActor*> Used;
    ForEachComponent<UPrimitiveComponent>(World, [&Used](const AActor* Actor, UPrimitiveComponent* Component) {
        TArray<UMaterialInterface*> Materials;
        Component->GetUsedMaterials(Materials);
        TSet<const UTexture*> Textures;
        for (const UMaterialInterface* Material : Materials)
        {
            if (Material)
            {
                Material->GetReferencedTexturesAndOverrides(Textures);
            }
        }
        Textures.Remove(nullptr);
        for (const UTexture* Texture : Textures)
        {
            Used.FindOrAdd(Texture, Actor);
        }
    });
    TArray<const UTexture*> Referenced;
    Used.GetKeys(Referenced);
    McpFinishTextureBuilds(Referenced);
    TArray<FEntry> Entries;
    int32 NotBuilt = 0;
    double TotalBytes = 0.0;
    for (const TPair<const UTexture*, const AActor*>& Pair : Used)
    {
        const int32 Width = int32(Pair.Key->GetSurfaceWidth());
        const int32 Height = int32(Pair.Key->GetSurfaceHeight());
        if (Width <= 0 || Height <= 0) // no platform data: neither its size nor its memory is known
        {
            ++NotBuilt;
            continue;
        }
        const double Bytes = double(Pair.Key->CalcTextureMemorySizeEnum(TMC_AllMips));
        TotalBytes += Bytes;
        Entries.Add(FEntry{Pair.Key, Pair.Value, Bytes, Width, Height});
    }
    if (OutMemory)
    {
        TSharedPtr<FJsonObject> Row = AuditRow(TEXT("texture_memory"), TEXT("textureMemoryMB"), TEXT("MB"), Budgets);
        Row->SetStringField(TEXT("measuredAs"),
                            TEXT("every texture the loaded level's materials load, at every mip, as built for the running platform"));
        Entries.Sort([](const FEntry& L, const FEntry& R) { return L.Bytes > R.Bytes; });
        TArray<TSharedPtr<FJsonValue>> Largest;
        for (const FEntry& Entry : Entries)
        {
            Largest.Add(EntryJson(Entry));
        }
        SetRows(Row, TEXT("largest"), Largest);
        if (Counted(Read, Row, Entries.Num(), NotBuilt))
        {
            Judge(Read, Row, TotalBytes / BytesPerMB);
        }
        *OutMemory = Row;
    }
    if (OutSize)
    {
        TSharedPtr<FJsonObject> Row = AuditRow(TEXT("texture_size"), TEXT("maxTextureSize"), TEXT("px"), Budgets);
        Entries.Sort([](const FEntry& L, const FEntry& R) { return FMath::Max(L.Width, L.Height) > FMath::Max(R.Width, R.Height); });
        Read.List(Row, TEXT("offenders"));
        for (const FEntry& Entry : Entries)
        {
            Read.Item(Row, TEXT("offenders"), EntryJson(Entry), FMath::Max(Entry.Width, Entry.Height)); // the rules keep those over the cap
        }
        if (Counted(Read, Row, Entries.Num(), NotBuilt))
        {
            if (Entries.Num() == 0)
            {
                NotMeasured(Read, Row, TEXT("the loaded level loads no texture"));
            }
            else
            {
                Judge(Read, Row, FMath::Max(Entries[0].Width, Entries[0].Height));
            }
        }
        *OutSize = Row;
    }
}
} // namespace McpPerfBudgets
