// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset thumbnail_sheet: a page of a folder's assets, or the assets named, as one numbered contact sheet of the thumbnails the editor
// keeps for them (none is rendered: rendering loads the asset), for the calling agent to look at and caption.

#include "Domains/AssetQuery/McpAssetQueryPrivate.h"
#include "Domains/AssetQuery/Retrieval/McpAssetIndex.h"
#include "Domains/Perception/McpPerceptionSheet.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"

namespace McpAssetQueryHandlers
{
namespace
{
constexpr int32 SheetTile = 192;
constexpr int32 SheetNameChars = 20; // with its number, what a 192 px label band shows uncut
const FColor SheetNone(70, 70, 74);

// The thumbnail fitted to a square tile, each tile pixel the mean of the thumbnail pixels it covers.
TArray<FColor> SheetTileOf(const TArray<uint8>& Bgra, int32 Width, int32 Height)
{
    TArray<FColor> Out;
    Out.Init(SheetNone, SheetTile * SheetTile);
    for (int32 Y = 0; Y < SheetTile; ++Y)
    {
        for (int32 X = 0; X < SheetTile; ++X)
        {
            const int32 X0 = X * Width / SheetTile, X1 = FMath::Max(X0 + 1, (X + 1) * Width / SheetTile);
            const int32 Y0 = Y * Height / SheetTile, Y1 = FMath::Max(Y0 + 1, (Y + 1) * Height / SheetTile);
            int32 Sum[3] = {0, 0, 0};
            for (int32 Sy = Y0; Sy < Y1; ++Sy)
            {
                for (int32 Sx = X0; Sx < X1; ++Sx)
                {
                    for (int32 C = 0; C < 3; ++C)
                    {
                        Sum[C] += Bgra[(Sy * Width + Sx) * 4 + C];
                    }
                }
            }
            const int32 Count = (X1 - X0) * (Y1 - Y0);
            Out[Y * SheetTile + X] = FColor(uint8(Sum[2] / Count), uint8(Sum[1] / Count), uint8(Sum[0] / Count), 255);
        }
    }
    return Out;
}

// The assets of Paths in their order; false once a refusal is sent. With a folder alone to ask for, one asset was looked for by
// guessing its place in the folder's list, call after call.
bool NamedAssets(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FMcpBridgeWebSocket>& Socket, const TArray<FString>& Paths, TArray<FAssetData>& Out)
{
    TArray<FString> Missing;
    for (const FString& Raw : Paths)
    {
        const FString Path = FPackageName::ObjectPathToPackageName(SanitizeProjectRelativePath(Raw));
        if (Path.IsEmpty() || !McpHandlerUtils::HeldPackage(Path))
        {
            Bridge->SendAutomationError(Socket, RequestId, McpPathRefusalMessage(TEXT("assetPaths"), Raw), TEXT("INVALID_PATH"));
            return false;
        }
        TArray<FAssetData> Found;
        FAssetRegistryModule::GetRegistry().GetAssetsByPackageName(FName(*Path), Found);
        if (Found.Num() > 0)
        {
            Out.Add(Found[0]);
        }
        else
        {
            Missing.Add(Path);
        }
    }
    if (Missing.Num() > 0)
    {
        Bridge->SendAutomationError(Socket, RequestId, FString::Printf(TEXT("Not assets in the project: %s."), *FString::Join(Missing, TEXT(", "))), TEXT("ASSET_NOT_FOUND"));
    }
    return Missing.Num() == 0;
}
} // namespace

bool HandleThumbnailSheet(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                          TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const FString FolderText = GetJsonStringField(Payload, TEXT("folder"), TEXT("/Game"));
    const FString Folder = SanitizeProjectRelativePath(FolderText);
    if (Folder.IsEmpty())
    {
        Bridge->SendAutomationError(Socket, RequestId, McpPathRefusalMessage(TEXT("folder"), FolderText), TEXT("INVALID_PATH"));
        return true;
    }
    FString Class = GetJsonStringField(Payload, TEXT("class"));
    int32 Dot = INDEX_NONE;
    Class = Class.FindLastChar(TEXT('.'), Dot) ? Class.Mid(Dot + 1) : Class;
    bool bUncaptioned = true;
    Payload->TryGetBoolField(TEXT("uncaptionedOnly"), bUncaptioned);
    const int32 Offset = FMath::Max(0, static_cast<int32>(GetJsonNumberField(Payload, TEXT("offset"), 0)));
    const int32 Limit = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("limit"), 12)), 1, 16);
    const McpAssetRetrieval::FIndex& Index = McpAssetRetrieval::TheIndex();
    // Only what a path-restricted caller may see, whatever folder the sheet ran from (/Game when omitted), so the page and
    // total count nothing else.
    const TArray<FString> Named = McpHandlerUtils::GetStringArrayField(Payload, TEXT("assetPaths"));
    TArray<FAssetData> Assets;
    if (Named.Num() > 0)
    {
        bUncaptioned = false;
        if (!NamedAssets(Bridge, RequestId, Socket, Named, Assets))
        {
            return true;
        }
    }
    else
    {
        Assets = McpAssetRetrieval::AssetsUnder(Folder, Class);
        Assets.RemoveAll([&Index, bUncaptioned](const FAssetData& Data)
        {
            return bUncaptioned && Index.Captions.Contains(Data.PackageName.ToString());
        });
    }
    TArray<McpPerception::Sheet::FTile> Tiles;
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Missing = 0;
    for (int32 At = Offset; At < Assets.Num() && At < Offset + Limit; ++At)
    {
        McpPerception::Sheet::FTile Tile;
        TArray<uint8> Bgra;
        int32 Width = 0, Height = 0;
        const bool bThumbnail = McpAssetRetrieval::ThumbnailOf(Assets[At], Bgra, Width, Height);
        Missing += bThumbnail ? 0 : 1;
        if (bThumbnail)
        {
            Tile.Pixels = SheetTileOf(Bgra, Width, Height);
        }
        else
        {
            Tile.Pixels.Init(SheetNone, SheetTile * SheetTile);
        }
        const FString Name = Assets[At].AssetName.ToString();
        Tile.Label = FString::Printf(TEXT("%d  %s"), At + 1, *(Name.Len() > SheetNameChars ? Name.Left(SheetNameChars - 2) + TEXT("..") : Name));
        Tiles.Add(MoveTemp(Tile));
        TSharedPtr<FJsonObject> Row = McpHandlerUtils::CreateResultObject();
        Row->SetNumberField(TEXT("number"), At + 1);
        Row->SetStringField(TEXT("assetPath"), Assets[At].PackageName.ToString());
        Row->SetStringField(TEXT("class"), McpAssetRetrieval::ClassOf(Assets[At]));
        Row->SetBoolField(TEXT("thumbnail"), bThumbnail);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetArrayField(TEXT("assets"), Rows);
    Result->SetNumberField(TEXT("total"), Assets.Num());
    if (Offset + Limit < Assets.Num())
    {
        Result->SetNumberField(TEXT("nextOffset"), Offset + Limit);
    }
    const FString Which = bUncaptioned ? TEXT("uncaptioned asset(s)") : TEXT("asset(s)");
    const FString Under = Named.Num() > 0 ? FString() : TEXT(" under ") + Folder;
    if (Tiles.Num() == 0)
    {
        McpHandlerUtils::MarkNoAssetsChanged(Result);
        Bridge->SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("No %s%s from %d (%d in all)."), *Which, *Under, Offset + 1, Assets.Num()), Result, FString());
        return true;
    }
    const FString Title = FString::Printf(TEXT("%s   %d-%d of %d %s"), Named.Num() > 0 ? TEXT("Named") : *Folder, Offset + 1, Offset + Tiles.Num(), Assets.Num(), *Which);
    int32 Width = 0, Height = 0;
    const TArray<FColor> Pixels = McpPerception::Sheet::Compose(Title, Tiles, FIntPoint(SheetTile, SheetTile), Width, Height);
    bool bKeepFile = true;
    Payload->TryGetBoolField(TEXT("keepFile"), bKeepFile);
    McpPerception::Sheet::Deliver(Pixels, Width, Height, TEXT("ThumbnailSheet"), bKeepFile, Result);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Sheet of %d %s%s (%d-%d of %d)%s."), Tiles.Num(), *Which, *Under, Offset + 1, Offset + Tiles.Num(), Assets.Num(),
                        Missing > 0 ? *FString::Printf(TEXT("; %d have no stored thumbnail"), Missing) : TEXT("")), Result, FString());
    return true;
}
} // namespace McpAssetQueryHandlers
