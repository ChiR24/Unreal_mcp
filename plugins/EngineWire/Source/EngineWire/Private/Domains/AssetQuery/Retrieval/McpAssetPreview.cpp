// Copyright (c) 2025 EngineWire Contributors
//
// manage_asset preview_asset: one asset drawn in the scene the editor draws its thumbnails in, which is no level: from any side,
// at any size, and a material on a mesh of one's choice. To look at a new material, sessions put it on an actor of the open level,
// moved the viewport there, and undid both again.

#include "Domains/AssetQuery/McpAssetQueryPrivate.h"
#include "Domains/Perception/McpPerceptionSheet.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsHeldAssets.h"
#include "Foundation/Viewport/McpScreenshotResample.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/ObjectThumbnail.h"
#include "ObjectTools.h"
#include "ThumbnailRendering/SceneThumbnailInfoWithPrimitive.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "ThumbnailRendering/ThumbnailRenderer.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace McpAssetQueryHandlers
{
namespace
{
// An asset keeps the side its thumbnail is drawn from, a material the shape it is drawn on. While this lives it has others, and
// is not marked as changed for it.
struct FLentView
{
    FLentView(UObject& InAsset, const FJsonObject& Payload, UStaticMesh* OnMesh)
        : Asset(InAsset), Property(FindFProperty<FObjectProperty>(InAsset.GetClass(), TEXT("ThumbnailInfo")))
    {
        const bool bTurned = Payload.HasField(TEXT("yaw")) || Payload.HasField(TEXT("pitch"));
        if (!Property || (!bTurned && !OnMesh))
        {
            Property = nullptr;
            return;
        }
        Own.Reset(Property->GetObjectPropertyValue_InContainer(&Asset));
        Lent.Reset(NewObject<USceneThumbnailInfoWithPrimitive>(GetTransientPackage()));
        if (const USceneThumbnailInfo* Kept = Cast<USceneThumbnailInfo>(Own.Get()))
        {
            Lent->OrbitPitch = Kept->OrbitPitch;
            Lent->OrbitYaw = Kept->OrbitYaw;
        }
        if (const USceneThumbnailInfoWithPrimitive* Shaped = Cast<USceneThumbnailInfoWithPrimitive>(Own.Get()))
        {
            Lent->PrimitiveType = Shaped->PrimitiveType;
            Lent->PreviewMesh = Shaped->PreviewMesh;
        }
        // The engine turns the asset before a camera that looks along +Y; said here is where the camera stands around it.
        double Angle = 0.0;
        Lent->OrbitYaw = Payload.TryGetNumberField(TEXT("yaw"), Angle) ? float(-90.0 - Angle) : Lent->OrbitYaw;
        Lent->OrbitPitch = Payload.TryGetNumberField(TEXT("pitch"), Angle) ? float(-Angle) : Lent->OrbitPitch;
        if (OnMesh)
        {
            Lent->PrimitiveType = TPT_None;
            Lent->PreviewMesh = FSoftObjectPath(OnMesh);
        }
        Property->SetObjectPropertyValue_InContainer(&Asset, Lent.Get());
    }

    ~FLentView()
    {
        if (Property)
        {
            Property->SetObjectPropertyValue_InContainer(&Asset, Own.Get());
        }
    }

    UObject& Asset;
    FObjectProperty* Property;
    TStrongObjectPtr<UObject> Own;
    TStrongObjectPtr<USceneThumbnailInfoWithPrimitive> Lent;
};

// The asset Field names; null with why.
UObject* Named(const FJsonObject& Payload, const TCHAR* Field, FString& OutWhy, FString& OutCode)
{
    FString Raw;
    Payload.TryGetStringField(Field, Raw);
    const FString Path = SanitizeProjectRelativePath(Raw);
    OutCode = TEXT("INVALID_PATH");
    OutWhy = McpPathRefusalMessage(Field, Raw);
    if (Path.IsEmpty() || !McpHandlerUtils::HeldPackage(FPackageName::ObjectPathToPackageName(Path)))
    {
        return nullptr;
    }
    OutCode = TEXT("ASSET_NOT_FOUND");
    OutWhy = FString::Printf(TEXT("%s: there is no asset %s."), Field, *Path);
    return McpAssetExists(Path) ? McpLoadAsset(Path) : nullptr;
}
} // namespace

FIntPoint DrawAssetPreview(UObject& Asset, const FJsonObject& Payload, UStaticMesh* OnMesh, int32 Size, TArray<FColor>& OutPixels)
{
    FObjectThumbnail Drawn;
    {
        const FLentView View(Asset, Payload, OnMesh);
        ThumbnailTools::RenderThumbnail(&Asset, Size, Size, ThumbnailTools::EThumbnailTextureFlushMode::AlwaysFlush, nullptr, &Drawn);
    }
    // A texture is drawn in its own shape, and no larger than it is.
    const FIntPoint Shape(Drawn.GetImageWidth(), Drawn.GetImageHeight());
    const TArray<uint8>& Bgra = Drawn.GetUncompressedImageData();
    OutPixels.Reset(Shape.X * Shape.Y);
    for (int32 At = 0; At + 3 < Bgra.Num() && OutPixels.Num() < Shape.X * Shape.Y; At += 4)
    {
        OutPixels.Add(FColor(Bgra[At + 2], Bgra[At + 1], Bgra[At], 255));
    }
    return OutPixels.Num() == Shape.X * Shape.Y ? Shape : FIntPoint::ZeroValue;
}

bool HandlePreviewAsset(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                        TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const auto Refuse = [&](const FString& Why, const FString& Code) {
        Bridge->SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    };
    FString Why, Code;
    UObject* const Asset = Named(*Payload, TEXT("assetPath"), Why, Code);
    UObject* const Shape = Asset && Payload->HasField(TEXT("onMesh")) ? Named(*Payload, TEXT("onMesh"), Why, Code) : nullptr;
    if (!Asset || (Payload->HasField(TEXT("onMesh")) && !Shape))
    {
        return Refuse(Why, Code);
    }
    UStaticMesh* const OnMesh = Cast<UStaticMesh>(Shape);
    if (Shape && (!OnMesh || !Asset->IsA<UMaterialInterface>()))
    {
        return Refuse(TEXT("onMesh shows a material on a static mesh: assetPath names the material, onMesh the mesh."), TEXT("INVALID_ARGUMENT"));
    }
    const FThumbnailRenderingInfo* const How = UThumbnailManager::Get().GetRenderingInfo(Asset);
    if (!How || !How->Renderer || !How->Renderer->CanVisualizeAsset(Asset))
    {
        return Refuse(FString::Printf(TEXT("%s has no look of its own to draw: the editor shows a %s by its class's icon."), *Asset->GetName(), *Asset->GetClass()->GetName()), TEXT("NOT_SUPPORTED"));
    }
    if (!FApp::CanEverRender())
    {
        return Refuse(TEXT("This editor does not render (it was started with -nullrhi), so it draws no preview."), TEXT("NO_RENDERER"));
    }
    // A material loaded or changed just now is drawn as a grey grid until its shaders are there. Waited for, unless the call says no.
    if (!Payload->HasField(TEXT("waitForShaders")))
    {
        Payload->SetBoolField(TEXT("waitForShaders"), true);
    }
    if (McpDeferForShaderCompile(Payload, [Weak = TWeakObjectPtr<UEngineWireSubsystem>(Bridge), RequestId, Socket](const TSharedPtr<FJsonObject>& Waited) {
            if (UEngineWireSubsystem* const Self = Weak.Get())
            {
                Self->RunLatentReply(RequestId, TEXT("manage_asset preview_asset"), [Self, RequestId, Waited, Socket]() { HandlePreviewAsset(Self, RequestId, Waited, Socket); });
            }
        }))
    {
        return true;
    }

    const int32 Size = FMath::Clamp(static_cast<int32>(GetJsonNumberField(Payload, TEXT("size"), 768)), 64, 2048);
    TArray<FColor> Pixels;
    const FIntPoint Shown = DrawAssetPreview(*Asset, *Payload, OnMesh, Size, Pixels);
    if (Shown.X <= 0 || Shown.Y <= 0)
    {
        return Refuse(FString::Printf(TEXT("%s was not drawn."), *Asset->GetName()), TEXT("CAPTURE_FAILED"));
    }
    const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
    const TSharedPtr<FJsonObject>* Wait = nullptr;
    if (Payload->TryGetObjectField(TEXT("shaderWait"), Wait) && GetJsonBoolField(*Wait, TEXT("timedOut"), false))
    {
        McpHandlerUtils::AppendWarning(Result, TEXT("Shaders or assets were still being built after 25 s, so what is seen may be the default grey: call again."));
    }
    bool bKeepFile = true;
    Payload->TryGetBoolField(TEXT("keepFile"), bKeepFile);
    McpPerception::Sheet::Deliver(Pixels, Shown.X, Shown.Y, TEXT("Preview_") + Asset->GetName(), bKeepFile, Result);
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("%s%s"), *Asset->GetName(), OnMesh ? *(TEXT(" on ") + OnMesh->GetName()) : TEXT("")), Result, FString());
    return true;
}
} // namespace McpAssetQueryHandlers
