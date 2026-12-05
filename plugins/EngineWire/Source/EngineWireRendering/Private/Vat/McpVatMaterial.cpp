// Copyright (c) 2025 EngineWire Contributors
//
// The material that plays a vertex animation texture: the frame is the time times FrameRate, wrapped over Frames and
// floored (no blending between frames, so no vertex is ever read half from one row and half from the next); each vertex
// reads its row of that frame through its lookup UV (the frame's row offset added to v), at mip 0 since it is read in
// the vertex shader. The offset and the normal are stored in the mesh's local space, so both are turned into world
// space: the offset drives World Position Offset, the normal the (world-space) Normal.

#include "Vat/McpVat.h"

#include "AssetToolsModule.h"
#include "Engine/Texture2D.h"
#include "Factories/MaterialFactoryNew.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionFloor.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureSampleParameter2D.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Misc/PackageName.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetToolsCreate.h"

namespace McpVat
{
namespace
{
template <typename T>
T* Node(UMaterial& Material, int32 X, int32 Y)
{
	return Cast<T>(UMaterialEditingLibrary::CreateMaterialExpression(&Material, T::StaticClass(), X, Y));
}

UMaterialExpressionScalarParameter* Scalar(UMaterial& Material, const TCHAR* Name, double Value, int32 Y)
{
	UMaterialExpressionScalarParameter* Out = Node<UMaterialExpressionScalarParameter>(Material, -1400, Y);
	Out->ParameterName = Name;
	Out->DefaultValue = static_cast<float>(Value);
	return Out;
}

UMaterialExpression* Binary(UMaterial& Material, UClass* Class, UMaterialExpression* A, UMaterialExpression* B, int32 X, int32 Y)
{
	UMaterialExpression* Out = UMaterialEditingLibrary::CreateMaterialExpression(&Material, Class, X, Y);
	UMaterialEditingLibrary::ConnectMaterialExpressions(A, FString(), Out, TEXT("A"));
	UMaterialEditingLibrary::ConnectMaterialExpressions(B, FString(), Out, TEXT("B"));
	return Out;
}

UMaterialExpression* Unary(UMaterial& Material, UClass* Class, UMaterialExpression* In, int32 X, int32 Y)
{
	UMaterialExpression* Out = UMaterialEditingLibrary::CreateMaterialExpression(&Material, Class, X, Y);
	UMaterialEditingLibrary::ConnectMaterialExpressions(In, FString(), Out, FString());
	return Out;
}

// Samples Texture (a parameter named Name) at UV, mip 0, into world space; returns the transform node.
UMaterialExpression* ReadLocal(UMaterial& Material, UTexture2D& Texture, const TCHAR* Name, UMaterialExpression* UV, int32 Y)
{
	UMaterialExpressionTextureSampleParameter2D* Sample = Node<UMaterialExpressionTextureSampleParameter2D>(Material, -300, Y);
	Sample->ParameterName = Name;
	Sample->Texture = &Texture;
	Sample->AutoSetSampleType();
	Sample->MipValueMode = TMVM_MipLevel;
	Sample->ConstMipValue = 0;
	UMaterialEditingLibrary::ConnectMaterialExpressions(UV, FString(), Sample, TEXT("UVs"));
	UMaterialExpressionTransform* World = Node<UMaterialExpressionTransform>(Material, -50, Y);
	World->TransformSourceType = TRANSFORMSOURCE_Local;
	World->TransformType = TRANSFORM_World;
	UMaterialEditingLibrary::ConnectMaterialExpressions(Sample, TEXT("RGB"), World, FString());
	return World;
}
} // namespace

UMaterial* WriteMaterial(const FString& Package, UTexture2D& Position, UTexture2D* Normal, const FBake& Bake, int32 Channel)
{
	IAssetTools& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString Unique, Name;
	Tools.CreateUniqueAssetName(Package, TEXT(""), Unique, Name);
	FString MakeError, MakeCode;
	UMaterial* Material = Cast<UMaterial>(McpCreateAssetChecked(Name, FPackageName::GetLongPackagePath(Unique), UMaterial::StaticClass(), NewObject<UMaterialFactoryNew>(), MakeError, MakeCode));
	if (!Material)
	{
		return nullptr;
	}
	UMaterialExpression* Rate = Scalar(*Material, TEXT("FrameRate"), Bake.FrameRate, -200);
	UMaterialExpression* Frames = Scalar(*Material, TEXT("Frames"), Bake.Layout.Frames, -100);
	UMaterialExpressionConstant* RowStep = Node<UMaterialExpressionConstant>(*Material, -1400, 0);
	RowStep->R = static_cast<float>(Bake.Layout.RowsPerFrame) / Bake.Layout.Height();
	UMaterialExpressionConstant* Zero = Node<UMaterialExpressionConstant>(*Material, -1400, 100);
	UMaterialExpression* Time = Node<UMaterialExpressionTime>(*Material, -1400, -300);
	UMaterialExpression* Played = Binary(*Material, UMaterialExpressionMultiply::StaticClass(), Time, Rate, -1200, -250);
	UMaterialExpression* Loops = Binary(*Material, UMaterialExpressionDivide::StaticClass(), Played, Frames, -1050, -250);
	UMaterialExpression* Into = Unary(*Material, UMaterialExpressionFrac::StaticClass(), Loops, -900, -250);
	UMaterialExpression* Frame = Unary(*Material, UMaterialExpressionFloor::StaticClass(), Binary(*Material, UMaterialExpressionMultiply::StaticClass(), Into, Frames, -750, -250), -600, -250);
	UMaterialExpression* Down = Binary(*Material, UMaterialExpressionMultiply::StaticClass(), Frame, RowStep, -750, 0);
	UMaterialExpression* Shift = Binary(*Material, UMaterialExpressionAppendVector::StaticClass(), Zero, Down, -600, 0);
	UMaterialExpressionTextureCoordinate* Lookup = Node<UMaterialExpressionTextureCoordinate>(*Material, -750, 150);
	Lookup->CoordinateIndex = Channel;
	UMaterialExpression* UV = Binary(*Material, UMaterialExpressionAdd::StaticClass(), Lookup, Shift, -450, 50);
	UMaterialEditingLibrary::ConnectMaterialProperty(ReadLocal(*Material, Position, TEXT("PositionTexture"), UV, 0), FString(), MP_WorldPositionOffset);
	if (Normal)
	{
		Material->bTangentSpaceNormal = false;
		UMaterialEditingLibrary::ConnectMaterialProperty(ReadLocal(*Material, *Normal, TEXT("NormalTexture"), UV, 300), FString(), MP_Normal);
	}
	UMaterialEditingLibrary::RecompileMaterial(Material);
	return Material;
}
} // namespace McpVat
