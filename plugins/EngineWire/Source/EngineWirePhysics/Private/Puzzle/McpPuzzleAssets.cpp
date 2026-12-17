// Copyright (c) 2025 EngineWire Contributors
//
// The materials a puzzle compile writes before it touches the level (McpPuzzleDirector.h): a plain one per kind of
// element in the puzzle folder, made through the material tools and shared by the puzzles kept there. Every path is
// checked before anything is written, so a compile that could not write one refuses with nothing written.

#include "Puzzle/McpPuzzleDirector.h"

#include "McpPhysicsLook.h"

#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"

namespace McpPuzzle
{
namespace
{
const TCHAR* const AssetKinds[LookCount] = {TEXT("Crate"), TEXT("Plate"), TEXT("Gate"), TEXT("Bridge")};

FVector AssetColour(int32 Look)
{
    static const FVector Colours[LookCount] = {FVector(0.42, 0.25, 0.1), FVector(0.9, 0.7, 0.05), FVector(0.7, 0.08, 0.06), FVector(0.55, 0.4, 0.22)};
    return Colours[Look];
}
} // namespace

bool PuzzleAssetSlot(const FString& PackagePath, const UClass& Class, const TCHAR* Change, UObject*& Found, FString& Why, FString& Code)
{
    Found = nullptr;
    if (McpCheckNewAssetPath(PackagePath, Why, Code))
    {
        return true;
    }
    if (Code != TEXT("ASSET_ALREADY_EXISTS"))
    {
        return false;
    }
    UObject* There = McpLoadAsset(PackagePath);
    if (!There || !There->IsA(&Class))
    {
        Why = FString::Printf(TEXT("%s holds an asset that is not a %s, where the puzzle keeps its own: %s."), *PackagePath, *Class.GetName(), Change);
        Code = TEXT("ASSET_TYPE_MISMATCH");
        return false;
    }
    Found = There;
    Why.Reset(), Code.Reset();
    return true;
}

bool CheckAssets(const FString& Folder, FAssets& Out, FString& Why, FString& Code)
{
    for (int32 K = 0; K < LookCount; ++K)
    {
        UObject* Found = nullptr;
        Out.Looks[K] = Folder / McpPhysicsLook::AssetName(FString::Printf(TEXT("M_Puzzle_%s"), AssetKinds[K]));
        if (!PuzzleAssetSlot(Out.Looks[K], *UMaterialInterface::StaticClass(), TEXT("give puzzleFolder another folder"), Found, Why, Code))
        {
            return false;
        }
        Out.Found[K] = Cast<UMaterialInterface>(Found);
    }
    return true;
}

bool MakeLooks(UEngineWireSubsystem& Bridge, const FString& RequestId, const FAssets& Assets, TArray<UMaterialInterface*>& Looks, TArray<FString>& Saved,
               FString& Why, FString& Code)
{
    Looks.Init(nullptr, LookCount);
    for (int32 K = 0; K < LookCount; ++K)
    {
        Looks[K] = Assets.Found[K];
        if (Looks[K])
        {
            continue;
        }
        const FString& Path = Assets.Looks[K];
        const TSharedPtr<FJsonObject> Create = MakeShared<FJsonObject>();
        Create->SetStringField(TEXT("subAction"), TEXT("create_material")), Create->SetStringField(TEXT("name"), FPackageName::GetShortName(Path));
        Create->SetStringField(TEXT("path"), FPackageName::GetLongPackagePath(Path)), Create->SetBoolField(TEXT("save"), true);
        const TSharedPtr<FJsonObject> Build = MakeShared<FJsonObject>();
        Build->SetStringField(TEXT("subAction"), TEXT("build_material_graph")), Build->SetStringField(TEXT("materialPath"), Path), Build->SetBoolField(TEXT("save"), true);
        Build->SetArrayField(TEXT("operations"), {McpPhysicsLook::Colour(TEXT("tint"), TEXT("Tint"), AssetColour(K)), McpPhysicsLook::Scalar(TEXT("rough"), TEXT("Roughness"), 0.8),
                                                  McpPhysicsLook::Link(TEXT("$tint.RGB"), TEXT("Main.BaseColor")), McpPhysicsLook::Link(TEXT("$rough"), TEXT("Main.Roughness"))});
        if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_") + AssetKinds[K], Create, TEXT("PUZZLE_LOOK_FAILED"), Why, Code))
        {
            return false;
        }
        Saved.Add(Path);
        if (!McpPhysicsLook::Run(Bridge, RequestId + TEXT("#puzzle_graph_") + AssetKinds[K], Build, TEXT("PUZZLE_LOOK_FAILED"), Why, Code))
        {
            return false;
        }
        Looks[K] = Cast<UMaterialInterface>(McpLoadAsset(Path));
        if (!Looks[K])
        {
            Why = FString::Printf(TEXT("%s was made, but does not load as a material."), *Path), Code = TEXT("PUZZLE_LOOK_FAILED");
            return false;
        }
    }
    return true;
}

} // namespace McpPuzzle
