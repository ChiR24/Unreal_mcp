#include "Domains/Texture/McpTextureShared.h"
#include "Safety/McpSafeOperations.h"

// create_vector_texture: vector shapes (circles, ellipses, rounded rectangles, polygons, regular polygons, stars, rings,
// lines and polylines) drawn in order into a texture with anti-aliased edges, for icons, badges, emblems, UI frames,
// decals and logos. Each shape is a signed distance in the shapes' own coordinate space (the viewBox, y down), so a
// pixel's coverage is how far its centre lies inside the edge, measured in pixels: one pixel of soft edge at any size.

#include "Domains/Texture/McpVectorShapes.h"

namespace McpTextureHandlers
{
TSharedPtr<FJsonObject> HandleCreateVectorTexture(const TSharedPtr<FJsonObject>& Params)
{
    TSharedPtr<FJsonObject> Response = McpHandlerUtils::CreateResultObject();
    FString Path, Name, Error;
    if (!ResolveOutputTarget(Params, TEXT("/Game/Textures"), FString(), Path, Name, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    int32 Width = 0, Height = 0;
    if (!ValidateGeneratedTextureDimensions(GetJsonNumberField(Params, TEXT("width"), 512), GetJsonNumberField(Params, TEXT("height"), 512),
                                            TEXT("width"), TEXT("height"), Width, Height, Error))
    {
        TEXTURE_ERROR_RESPONSE(Error);
    }
    // The shapes' coordinate space: viewBox {width, height}, 100 x 100 by default, y down from the top-left corner.
    double ViewW = 100.0, ViewH = 100.0;
    const TSharedPtr<FJsonObject>* ViewObj = nullptr;
    if (Params->TryGetObjectField(TEXT("viewBox"), ViewObj) && ViewObj && ViewObj->IsValid())
    {
        ViewW = GetJsonNumberField(*ViewObj, TEXT("width"), 100.0);
        ViewH = GetJsonNumberField(*ViewObj, TEXT("height"), 100.0);
    }
    if (ViewW <= 0.0 || ViewH <= 0.0)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("viewBox width and height must be above 0."));
    }
    const TArray<TSharedPtr<FJsonValue>>* ShapesArr = nullptr;
    if (!Params->TryGetArrayField(TEXT("shapes"), ShapesArr) || !ShapesArr || ShapesArr->Num() == 0 || ShapesArr->Num() > 512)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("shapes is required: 1 to 512 shapes, drawn in order, each {type, ...its size, fill, stroke, strokeWidth}."));
    }
    TArray<McpVectorShapes::FVecShape> Shapes;
    Shapes.SetNum(ShapesArr->Num());
    for (int32 I = 0; I < ShapesArr->Num(); ++I)
    {
        const TSharedPtr<FJsonObject>* Obj = nullptr;
        if (!(*ShapesArr)[I]->TryGetObject(Obj) || !Obj || !Obj->IsValid())
        {
            TEXTURE_ERROR_RESPONSE(FString::Printf(TEXT("shapes[%d] is not an object."), I));
        }
        if (!McpVectorShapes::ParseShape(*Obj, I, Shapes[I], Error))
        {
            TEXTURE_ERROR_RESPONSE(Error);
        }
    }

    FLinearColor Back(0, 0, 0, 0);
    if (!McpVectorShapes::ReadColorField(Params, TEXT("backgroundColor"), Back, Error))
    {
        Response->SetStringField(TEXT("errorCode"), TEXT("INVALID_PARAMETER_TYPE"));
        TEXTURE_ERROR_RESPONSE(Error);
    }
    // Straight-alpha canvas in display colour, composited front to back in draw order ("over").
    TArray<FLinearColor> Canvas;
    Canvas.Init(Back, Width * Height);
    const double SX = ViewW / Width, SY = ViewH / Height;
    // One pixel of soft edge, in viewBox units: coverage = 0.5 - d / Px, clamped.
    const double Px = FMath::Max(SX, SY);
    int32 Drawn = 0;
    for (const McpVectorShapes::FVecShape& S : Shapes)
    {
        const int32 X0 = FMath::Clamp(FMath::FloorToInt(S.Bounds.Min.X / SX) - 1, 0, Width - 1);
        const int32 X1 = FMath::Clamp(FMath::CeilToInt(S.Bounds.Max.X / SX) + 1, 0, Width - 1);
        const int32 Y0 = FMath::Clamp(FMath::FloorToInt(S.Bounds.Min.Y / SY) - 1, 0, Height - 1);
        const int32 Y1 = FMath::Clamp(FMath::CeilToInt(S.Bounds.Max.Y / SY) + 1, 0, Height - 1);
        const FVector2D GDir(FMath::Cos(FMath::DegreesToRadians(S.GradientAngle)), FMath::Sin(FMath::DegreesToRadians(S.GradientAngle)));
        double GMin = TNumericLimits<double>::Max(), GMax = TNumericLimits<double>::Lowest();
        for (const FVector2D& Corner : {S.Bounds.Min, S.Bounds.Max, FVector2D(S.Bounds.Min.X, S.Bounds.Max.Y), FVector2D(S.Bounds.Max.X, S.Bounds.Min.Y)})
        {
            const double T = FVector2D::DotProduct(Corner, GDir);
            GMin = FMath::Min(GMin, T); GMax = FMath::Max(GMax, T);
        }
        bool bTouched = false;
        for (int32 Y = Y0; Y <= Y1; ++Y)
        {
            for (int32 X = X0; X <= X1; ++X)
            {
                const FVector2D P((X + 0.5) * SX, (Y + 0.5) * SY);
                const double D = McpVectorShapes::ShapeDistance(S, P);
                FLinearColor& Dst = Canvas[Y * Width + X];
                const auto Over = [&Dst](const FLinearColor& Src, float A)
                {
                    if (A <= 0.f) return;
                    const float OutA = A + Dst.A * (1.f - A);
                    const FLinearColor Rgb = OutA > 0.f ? (Src * A + Dst * Dst.A * (1.f - A)) / OutA : Src;
                    Dst = FLinearColor(Rgb.R, Rgb.G, Rgb.B, OutA);
                };
                const float FillA = S.bHasFill ? static_cast<float>(FMath::Clamp(0.5 - D / Px, 0.0, 1.0)) : 0.f;
                const float StrokeA = S.bHasStroke && S.StrokeWidth > 0.0 ? static_cast<float>(FMath::Clamp(0.5 - (FMath::Abs(D) - S.StrokeWidth * 0.5) / Px, 0.0, 1.0)) : 0.f;
                if (FillA <= 0.f && StrokeA <= 0.f) continue;
                bTouched = true;
                if (S.bErase)
                {
                    Dst.A *= 1.f - FMath::Max(FillA, StrokeA) * static_cast<float>(S.Opacity);
                    continue;
                }
                if (FillA > 0.f)
                {
                    FLinearColor C = S.Fill;
                    if (S.bHasFillTo)
                    {
                        const float T = static_cast<float>(FMath::Clamp((FVector2D::DotProduct(P, GDir) - GMin) / FMath::Max(GMax - GMin, 1e-9), 0.0, 1.0));
                        C = S.Fill * (1.f - T) + S.FillTo * T;
                    }
                    Over(C, FillA * C.A * static_cast<float>(S.Opacity));
                }
                if (StrokeA > 0.f) Over(S.Stroke, StrokeA * S.Stroke.A * static_cast<float>(S.Opacity));
            }
        }
        Drawn += bTouched ? 1 : 0;
    }

    TArray<uint8> Pixels;
    Pixels.SetNumUninitialized(Width * Height * 4);
    int32 Covered = 0;
    for (int32 I = 0; I < Canvas.Num(); ++I)
    {
        const FColor Q = Canvas[I].GetClamped().QuantizeRound();
        Pixels[I * 4 + 0] = Q.B; Pixels[I * 4 + 1] = Q.G; Pixels[I * 4 + 2] = Q.R; Pixels[I * 4 + 3] = Q.A;
        Covered += Q.A > 0 ? 1 : 0;
    }
    const FString Package = NormalizeTexturePath(Path / Name);
    const bool bExisted = FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package);
    UTexture2D* NewTexture = CreateEmptyTexture(Path, Name, Width, Height, false);
    if (!NewTexture)
    {
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to create the texture"));
    }
    // forUI: drawn 1:1 on screen (no mips, UI group, uncompressed with alpha), the way an icon or HUD frame is used.
    const bool bForUI = GetJsonBoolField(Params, TEXT("forUI"), false);
    if (bForUI)
    {
        NewTexture->CompressionSettings = TC_EditorIcon;
        NewTexture->LODGroup = TEXTUREGROUP_UI;
        NewTexture->MipGenSettings = TMGS_NoMipmaps;
    }
    if (!UpdateTextureBGRA8(NewTexture, Width, Height, Pixels))
    {
        // A texture made by this call goes again rather than stay empty at the path.
        if (!bExisted)
        {
            McpSafeOperations::McpDeleteAssetAndFile(NewTexture->GetPathName());
        }
        TEXTURE_ERROR_RESPONSE(TEXT("Failed to write the texture's pixels"));
    }
    const bool bSaved = SaveTextureAsset(NewTexture);
    Response->SetBoolField(TEXT("success"), true);
    Response->SetStringField(TEXT("message"), FString::Printf(TEXT("Vector texture '%s' drawn: %d of %d shapes touch it."), *Name, Drawn, Shapes.Num()));
    Response->SetNumberField(TEXT("width"), Width);
    Response->SetNumberField(TEXT("height"), Height);
    Response->SetNumberField(TEXT("shapes"), Shapes.Num());
    Response->SetNumberField(TEXT("shapesDrawn"), Drawn);
    Response->SetNumberField(TEXT("coverage"), static_cast<double>(Covered) / (Width * Height));
    Response->SetBoolField(TEXT("forUI"), bForUI);
    Response->SetBoolField(TEXT("saved"), bSaved);
    if (Drawn < Shapes.Num())
    {
        Response->SetArrayField(TEXT("warnings"), {MakeShared<FJsonValueString>(FString::Printf(
            TEXT("%d shape(s) lie outside the %gx%g viewBox and draw nothing."), Shapes.Num() - Drawn, ViewW, ViewH))});
    }
    McpHandlerUtils::AddVerification(Response, NewTexture);
    return Response;
}
}
