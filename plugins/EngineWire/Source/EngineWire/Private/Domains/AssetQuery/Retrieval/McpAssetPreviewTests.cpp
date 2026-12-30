// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetQuery/McpAssetQueryPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/MaterialAuthoring/McpMatPrivate.h"
#include "Editor.h"
#include "EditorFramework/ThumbnailInfo.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetPreviewTest, "EngineWire.AssetQuery.Preview",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace AssetPreviewTests
{
FString CodeFor(const TCHAR* Asset, const TCHAR* OnMesh)
{
    const TSharedPtr<FJsonObject> Ask = MakeShared<FJsonObject>();
    Ask->SetStringField(TEXT("assetPath"), Asset);
    if (OnMesh)
    {
        Ask->SetStringField(TEXT("onMesh"), OnMesh);
    }
    UEngineWireSubsystem* const Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    return McpCaptureResponse(TEXT("preview-asset"), [&] { McpAssetQueryHandlers::HandlePreviewAsset(Bridge, TEXT("preview-asset"), Ask, nullptr); }).ErrorCode;
}

// Where Material shows, drawn on Mesh and seen from Yaw and Pitch: the share of its own frame it fills, and that frame's width by its height.
FVector2D Seen(UMaterial& Material, const TCHAR* Mesh, double Yaw, double Pitch)
{
    FJsonObject Ask;
    Ask.SetNumberField(TEXT("yaw"), Yaw);
    Ask.SetNumberField(TEXT("pitch"), Pitch);
    TArray<FColor> Pixels;
    const int32 Size = McpAssetQueryHandlers::DrawAssetPreview(Material, Ask, LoadObject<UStaticMesh>(nullptr, Mesh), 256, Pixels).X;
    FIntRect Frame(Size, Size, 0, 0);
    int32 Red = 0;
    for (int32 At = 0; At < Pixels.Num(); ++At)
    {
        if (Pixels[At].R > 80 + Pixels[At].G + Pixels[At].B)
        {
            ++Red;
            Frame.Include(FIntPoint(At % Size, At / Size));
        }
    }
    return Red ? FVector2D(double(Red) / ((Frame.Width() + 1) * (Frame.Height() + 1)), double(Frame.Width() + 1) / (Frame.Height() + 1)) : FVector2D::ZeroVector;
}
} // namespace AssetPreviewTests

// A material on a mesh of one's choice, from any side, its own thumbnail settings left as they were: a cone is a disc from above
// and a triangle from the side, a cube turned by an eighth is wider. And what has no look, or no such mesh, is refused.
bool FMcpAssetPreviewTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace AssetPreviewTests;
    TestEqual(TEXT("an asset that is not there"), CodeFor(TEXT("/Game/McpNoSuchAsset"), nullptr), FString(TEXT("ASSET_NOT_FOUND")));
    TestEqual(TEXT("a mesh on a mesh"), CodeFor(TEXT("/Engine/BasicShapes/Cube"), TEXT("/Engine/BasicShapes/Cone")), FString(TEXT("INVALID_ARGUMENT")));
    TestEqual(TEXT("a library of macros has no look"), CodeFor(TEXT("/Engine/EditorBlueprintResources/StandardMacros"), nullptr), FString(TEXT("NOT_SUPPORTED")));
    if (!FApp::CanEverRender())
    {
        TestEqual(TEXT("an editor that does not render says so"), CodeFor(TEXT("/Engine/BasicShapes/Cube"), nullptr), FString(TEXT("NO_RENDERER")));
        return true;
    }
    UMaterial* const Material = NewObject<UMaterial>(GetTransientPackage());
    Material->SetShadingModel(MSM_Unlit);
    UMaterialExpressionConstant3Vector* const Red = Cast<UMaterialExpressionConstant3Vector>(
        UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionConstant3Vector::StaticClass(), -300, 0));
    Red->Constant = FLinearColor(1.f, 0.f, 0.f);
    UMaterialEditingLibrary::ConnectMaterialProperty(Red, FString(), MP_EmissiveColor);
    McpMaterialAuthoringHandlers::McpRecompileEdited(Material);
    Material->EnsureIsComplete();
    const UObject* const Before = Material->ThumbnailInfo.Get();
    const FVector2D Above = Seen(*Material, TEXT("/Engine/BasicShapes/Cone.Cone"), 0.0, 89.0);
    const FVector2D Beside = Seen(*Material, TEXT("/Engine/BasicShapes/Cone.Cone"), 0.0, 0.0);
    TestTrue(FString::Printf(TEXT("a disc from above fills three quarters and more of its frame (%.2f)"), Above.X), Above.X > 0.72 && Above.X < 0.85);
    TestTrue(FString::Printf(TEXT("a triangle from the side half of it (%.2f)"), Beside.X), Beside.X > 0.42 && Beside.X < 0.62);
    const FVector2D Square = Seen(*Material, TEXT("/Engine/BasicShapes/Cube.Cube"), 0.0, 0.0);
    const FVector2D Turned = Seen(*Material, TEXT("/Engine/BasicShapes/Cube.Cube"), 45.0, 0.0);
    TestTrue(FString::Printf(TEXT("a cube is as wide as high, turned by an eighth wider (%.2f, %.2f)"), Square.Y, Turned.Y), FMath::Abs(Square.Y - 1.0) < 0.06 && Turned.Y > 1.1); // its near edge looks taller
    TestTrue(TEXT("the material's own thumbnail settings are as they were"), Material->ThumbnailInfo.Get() == Before);
    UTexture2D* const Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Engine/EngineResources/DefaultTexture.DefaultTexture"));
    TArray<FColor> Pixels;
    TestEqual(TEXT("a texture is as large as it is"), McpAssetQueryHandlers::DrawAssetPreview(*Texture, FJsonObject(), nullptr, 2048, Pixels), FIntPoint(Texture->GetSizeX(), Texture->GetSizeY()));
    return true;
}
#endif
