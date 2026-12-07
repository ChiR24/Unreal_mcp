// Copyright (c) 2025 EngineWire Contributors
// The hard-surface program read from JSON.

#include "HardSurface/McpHardSurface.h"

#include "Dom/JsonObject.h"
#include "Domains/Geometry/Spatial/McpSpatialMeshes.h"
#include "Engine/StaticMesh.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPPaths.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#if MCP_HAS_FULL_GEOMETRY_SCRIPT
#include "GeometryScript/MeshBooleanFunctions.h"
#include "UDynamicMesh.h"
#endif

namespace McpHardSurface
{
namespace
{
FVector3d ReadVec(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, const FVector3d& Default)
{
	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (Json->TryGetObjectField(Field, Obj) && Obj && Obj->IsValid())
	{
		double X = Default.X, Y = Default.Y, Z = Default.Z;
		(*Obj)->TryGetNumberField(TEXT("x"), X);
		(*Obj)->TryGetNumberField(TEXT("y"), Y);
		(*Obj)->TryGetNumberField(TEXT("z"), Z);
		return FVector3d(X, Y, Z);
	}
	const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
	if (Json->TryGetArrayField(Field, Arr) && Arr && Arr->Num() == 3)
	{
		return FVector3d((*Arr)[0]->AsNumber(), (*Arr)[1]->AsNumber(), (*Arr)[2]->AsNumber());
	}
	return Default;
}

FRotator ReadRot(const TSharedPtr<FJsonObject>& Json)
{
	const TSharedPtr<FJsonObject>* Obj = nullptr;
	if (!Json->TryGetObjectField(TEXT("rotation"), Obj) || !Obj || !Obj->IsValid()) return FRotator::ZeroRotator;
	double P = 0, Y = 0, R = 0;
	(*Obj)->TryGetNumberField(TEXT("pitch"), P);
	(*Obj)->TryGetNumberField(TEXT("yaw"), Y);
	(*Obj)->TryGetNumberField(TEXT("roll"), R);
	return FRotator(P, Y, R);
}

double Num(const TSharedPtr<FJsonObject>& Json, const TCHAR* Field, double Default)
{
	double V = Default;
	Json->TryGetNumberField(Field, V);
	return V;
}
} // namespace

bool ParseProgram(const TSharedPtr<FJsonObject>& Json, FProgram& Out, FString& OutError, FString& OutCode)
{
	OutCode = TEXT("INVALID_ARGUMENT");
	const TArray<TSharedPtr<FJsonValue>>* Parts = nullptr;
	if (!Json.IsValid() || !Json->TryGetArrayField(TEXT("parts"), Parts) || !Parts || Parts->Num() == 0)
	{
		OutError = TEXT("parts needs at least one part: {shape: box|cylinder|sphere|capsule|prism|cage|mesh, op: union|subtract|intersect, ...}");
		return false;
	}
	Out.Tolerance = FMath::Clamp(Num(Json, TEXT("tolerance"), 0.05), 1e-3, 10.0);
	Out.HardAngleDeg = FMath::Clamp(Num(Json, TEXT("hardAngle"), 30.0), 1.0, 179.0);
	Out.UvScale = FMath::Max(1e-3, Num(Json, TEXT("uvScale"), 100.0));
	Out.bRepair = !Json->HasField(TEXT("repair")) || Json->GetBoolField(TEXT("repair"));
	Out.Precision = Json->HasField(TEXT("precision")) ? FMath::Clamp(Num(Json, TEXT("precision"), 1e-4), 1e-7, 1.0) : -1.0;
	for (int32 I = 0; I < Parts->Num(); ++I)
	{
		const TSharedPtr<FJsonObject> J = (*Parts)[I]->AsObject();
		if (!J.IsValid())
		{
			OutError = FString::Printf(TEXT("parts[%d] is not an object"), I);
			return false;
		}
		FPart P;
		P.Name = J->HasField(TEXT("name")) ? J->GetStringField(TEXT("name")) : FString::Printf(TEXT("part%d"), I);
		const FString Shape = J->HasField(TEXT("shape")) ? J->GetStringField(TEXT("shape")).ToLower() : FString(TEXT("box"));
		static const TMap<FString, EShape> Shapes = {{TEXT("box"), EShape::Box}, {TEXT("cylinder"), EShape::Cylinder}, {TEXT("sphere"), EShape::Sphere},
			{TEXT("capsule"), EShape::Capsule}, {TEXT("prism"), EShape::Prism}, {TEXT("cage"), EShape::Cage}, {TEXT("mesh"), EShape::Mesh}};
		const EShape* Found = Shapes.Find(Shape);
		if (!Found)
		{
			OutError = FString::Printf(TEXT("parts[%d].shape '%s' is not box, cylinder, sphere, capsule, prism, cage or mesh"), I, *Shape);
			return false;
		}
		P.Shape = *Found;
		const FString OpName = J->HasField(TEXT("op")) ? J->GetStringField(TEXT("op")).ToLower() : FString(TEXT("union"));
		static const TMap<FString, McpSpatial::EBoolOp> Ops = {{TEXT("union"), McpSpatial::EBoolOp::Union}, {TEXT("add"), McpSpatial::EBoolOp::Union},
			{TEXT("subtract"), McpSpatial::EBoolOp::Difference}, {TEXT("difference"), McpSpatial::EBoolOp::Difference},
			{TEXT("intersect"), McpSpatial::EBoolOp::Intersection}, {TEXT("intersection"), McpSpatial::EBoolOp::Intersection}};
		if (const McpSpatial::EBoolOp* Op = Ops.Find(OpName)) P.Op = *Op;
		else
		{
			OutError = FString::Printf(TEXT("parts[%d].op is not union, subtract or intersect"), I);
			return false;
		}
		P.Placement = FTransform(ReadRot(J).Quaternion(), ReadVec(J, TEXT("location"), FVector3d::ZeroVector));
		P.Size = ReadVec(J, TEXT("size"), FVector3d(100.0));
		P.Bevel = FMath::Max(0.0, Num(J, TEXT("bevel"), 0.0));
		P.Radius = Num(J, TEXT("radius"), 50.0);
		P.Height = Num(J, TEXT("height"), 100.0);
		P.Levels = FMath::Clamp(static_cast<int32>(Num(J, TEXT("levels"), 2.0)), 0, 5);
		P.Material = FMath::Clamp(static_cast<int32>(Num(J, TEXT("material"), 0.0)), 0, 63);
		P.Count = FMath::Clamp(static_cast<int32>(Num(J, TEXT("count"), 1.0)), 1, 256);
		P.Step = ReadVec(J, TEXT("step"), FVector3d::ZeroVector);
		P.RadialCount = FMath::Clamp(static_cast<int32>(Num(J, TEXT("radialCount"), 1.0)), 1, 256);
		P.RadialAxis = ReadVec(J, TEXT("radialAxis"), FVector3d::UnitZ()).GetSafeNormal();
		if (P.RadialAxis.IsNearlyZero()) P.RadialAxis = FVector3d::UnitZ();
		P.RadialCenter = ReadVec(J, TEXT("radialCenter"), FVector3d::ZeroVector);
		if (P.Count * P.RadialCount > 1024)
		{
			OutError = FString::Printf(TEXT("parts[%d] repeats %d times; at most 1024 copies a part"), I, P.Count * P.RadialCount);
			return false;
		}
		const bool bRound = P.Shape == EShape::Cylinder || P.Shape == EShape::Sphere || P.Shape == EShape::Capsule;
		if ((P.Shape == EShape::Box && (P.Size.X <= 0 || P.Size.Y <= 0 || P.Size.Z <= 0)) || (bRound && P.Radius <= 0.0) ||
			((P.Shape == EShape::Cylinder || P.Shape == EShape::Prism || P.Shape == EShape::Capsule) && P.Height <= 0.0))
		{
			OutError = FString::Printf(TEXT("parts[%d] (%s) needs a positive size, radius and height"), I, *P.Name);
			return false;
		}
		if (P.Shape == EShape::Capsule && P.Height < 2.0 * P.Radius) P.Height = 2.0 * P.Radius;
		if (P.Shape == EShape::Prism)
		{
			const TArray<TSharedPtr<FJsonValue>>* Profile = nullptr;
			if (J->TryGetArrayField(TEXT("profile"), Profile) && Profile)
			{
				for (const TSharedPtr<FJsonValue>& V : *Profile)
				{
					const TArray<TSharedPtr<FJsonValue>>* XY = nullptr;
					const TSharedPtr<FJsonObject>* Obj = nullptr;
					if (V->TryGetArray(XY) && XY && XY->Num() >= 2) P.Profile.Add(FVector2d((*XY)[0]->AsNumber(), (*XY)[1]->AsNumber()));
					else if (V->TryGetObject(Obj) && Obj) P.Profile.Add(FVector2d(Num(*Obj, TEXT("x"), 0.0), Num(*Obj, TEXT("y"), 0.0)));
				}
			}
			if (P.Profile.Num() < 3)
			{
				OutError = FString::Printf(TEXT("parts[%d] (prism) needs a profile of at least three [x, y] points"), I);
				return false;
			}
		}
		if (P.Shape == EShape::Cage)
		{
			const TArray<TSharedPtr<FJsonValue>>* Verts = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Faces = nullptr;
			if (J->TryGetArrayField(TEXT("cageVertices"), Verts) && Verts)
			{
				for (const TSharedPtr<FJsonValue>& V : *Verts)
				{
					const TArray<TSharedPtr<FJsonValue>>* XYZ = nullptr;
					if (V->TryGetArray(XYZ) && XYZ && XYZ->Num() == 3) P.CageVertices.Add(FVector3d((*XYZ)[0]->AsNumber(), (*XYZ)[1]->AsNumber(), (*XYZ)[2]->AsNumber()));
				}
			}
			if (J->TryGetArrayField(TEXT("cageFaces"), Faces) && Faces)
			{
				for (const TSharedPtr<FJsonValue>& F : *Faces)
				{
					const TArray<TSharedPtr<FJsonValue>>* Loop = nullptr;
					TArray<int32> Face;
					if (F->TryGetArray(Loop) && Loop)
					{
						for (const TSharedPtr<FJsonValue>& X : *Loop) Face.Add(static_cast<int32>(X->AsNumber()));
					}
					P.CageFaces.Add(Face);
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Creases = nullptr;
			if (J->TryGetArrayField(TEXT("creases"), Creases) && Creases)
			{
				for (const TSharedPtr<FJsonValue>& C : *Creases)
				{
					const TSharedPtr<FJsonObject>* Obj = nullptr;
					const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
					FCrease Crease;
					if (C->TryGetObject(Obj) && Obj)
					{
						Crease.A = static_cast<int32>(Num(*Obj, TEXT("a"), -1));
						Crease.B = static_cast<int32>(Num(*Obj, TEXT("b"), -1));
						Crease.Sharpness = Num(*Obj, TEXT("sharpness"), 10.0);
					}
					else if (C->TryGetArray(Arr) && Arr && Arr->Num() >= 2)
					{
						Crease.A = static_cast<int32>((*Arr)[0]->AsNumber());
						Crease.B = static_cast<int32>((*Arr)[1]->AsNumber());
						Crease.Sharpness = Arr->Num() > 2 ? (*Arr)[2]->AsNumber() : 10.0;
					}
					P.Creases.Add(Crease);
				}
			}
			const TArray<TSharedPtr<FJsonValue>>* Corners = nullptr;
			if (J->TryGetArrayField(TEXT("corners"), Corners) && Corners)
			{
				for (const TSharedPtr<FJsonValue>& C : *Corners)
				{
					const TSharedPtr<FJsonObject>* Obj = nullptr;
					if (C->TryGetObject(Obj) && Obj) P.Corners.Add(static_cast<int32>(Num(*Obj, TEXT("vertex"), -1)), Num(*Obj, TEXT("sharpness"), 10.0));
					else P.Corners.Add(static_cast<int32>(C->AsNumber()), 10.0);
				}
			}
			if (P.CageVertices.Num() < 4 || P.CageFaces.Num() < 4)
			{
				OutError = FString::Printf(TEXT("parts[%d] (cage) needs cageVertices ([x, y, z] each) and cageFaces (vertex index loops, counter-clockwise from outside) of a closed surface"), I);
				return false;
			}
		}
		if (P.Shape == EShape::Mesh)
		{
			P.MeshPath = J->HasField(TEXT("meshPath")) ? J->GetStringField(TEXT("meshPath")) : FString();
			P.StaticMesh = P.MeshPath.IsEmpty() ? nullptr : Cast<UStaticMesh>(McpLoadAsset(SanitizeProjectRelativePath(P.MeshPath)));
			if (!P.StaticMesh)
			{
				OutError = FString::Printf(TEXT("parts[%d] (mesh): static mesh not found: %s"), I, *P.MeshPath);
				OutCode = TEXT("ASSET_NOT_FOUND");
				return false;
			}
		}
		Out.Parts.Add(MoveTemp(P));
	}
	return true;
}
} // namespace McpHardSurface
