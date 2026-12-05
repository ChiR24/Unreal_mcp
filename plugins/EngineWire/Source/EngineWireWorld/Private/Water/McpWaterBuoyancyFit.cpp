// Copyright (c) 2025 EngineWire Contributors
//
// build_environment fit_buoyancy: pontoons and a buoyancy coefficient that float an actor at the draft asked for. The
// pontoons go under the hull's corners (its collision bounds), the coefficient is solved from the same balance verify_water
// checks (McpBuoyancy: the weight against each pontoon's submerged cap and share), and the result is judged by
// verify_water before the reply.

#include "Water/McpWaterVerify.h"

#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/Reflection/McpReflectRead.h"
#include "GameFramework/Actor.h"
#include "ScopedTransaction.h"

namespace McpWaterVerify
{
namespace
{
UObject* FindOrAddBuoyancy(AActor* Actor, UClass* Class, bool& bOutAdded)
{
	bOutAdded = false;
	TInlineComponentArray<UActorComponent*> Components(Actor);
	for (UActorComponent* Component : Components)
	{
		if (Component && Component->IsA(Class))
		{
			return Component;
		}
	}
	UActorComponent* Added = NewObject<UActorComponent>(Actor, Class, MakeUniqueObjectName(Actor, Class, TEXT("Buoyancy")), RF_Transactional);
	Actor->AddInstanceComponent(Added);
	Added->RegisterComponent();
	bOutAdded = true;
	return Added;
}

// Writes the pontoons into BuoyancyData.Pontoons and the coefficient and force cap beside them.
void WritePontoons(UObject* Buoyancy, const TArray<FVector>& Centres, double Radius)
{
	const UScriptStruct* DataType = nullptr;
	void* Data = const_cast<void*>(McpReflect::Struct(Buoyancy, Buoyancy->GetClass(), TEXT("BuoyancyData"), DataType));
	FArrayProperty* Array = CastField<FArrayProperty>(McpReflect::Field(DataType, TEXT("Pontoons")));
	FStructProperty* Type = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
	if (!Data || !Type)
	{
		return;
	}
	FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(Data));
	Helper.EmptyAndAddValues(Centres.Num());
	for (int32 I = 0; I < Centres.Num(); ++I)
	{
		uint8* Pontoon = Helper.GetRawPtr(I);
		if (FStructProperty* Location = CastField<FStructProperty>(McpReflect::Field(Type->Struct, TEXT("RelativeLocation"))))
		{
			*Location->ContainerPtrToValuePtr<FVector>(Pontoon) = Centres[I];
		}
		McpReflect::SetNumber(Pontoon, Type->Struct, TEXT("Radius"), Radius);
	}
}

// Whether this engine's buoyancy component keeps its pontoons in BuoyancyData.Pontoons, read off the class default so a
// refusal adds no component.
bool HasPontoons(UClass* Class)
{
	const UScriptStruct* DataType = nullptr;
	const void* Data = McpReflect::Struct(Class->GetDefaultObject(), Class, TEXT("BuoyancyData"), DataType);
	return Data && CastField<FArrayProperty>(McpReflect::Field(DataType, TEXT("Pontoons")));
}
} // namespace

bool HandleFitBuoyancy(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
	TSharedPtr<FMcpBridgeWebSocket> Socket)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	const FString Name = GetJsonStringField(Payload, TEXT("actor"));
	AActor* Actor = World && !Name.IsEmpty() ? FindActorByNameInWorldForMcp(World, Name, false) : nullptr;
	UClass* Class = McpReflect::FindClass(TEXT("/Script/Water.BuoyancyComponent"));
	UPrimitiveComponent* Body = Actor ? Cast<UPrimitiveComponent>(Actor->GetRootComponent()) : nullptr;
	if (!Actor || !Class || !Body)
	{
		Bridge.SendAutomationError(Socket, RequestId, !Actor ? FString::Printf(TEXT("actor '%s' is no actor in the level."), *Name)
			: !Class ? FString(TEXT("The Water plugin's buoyancy component is not loaded.")) : FString(TEXT("The actor's root component is no primitive, so nothing can float it.")),
			!Actor ? TEXT("ACTOR_NOT_FOUND") : !Class ? TEXT("WATER_PLUGIN_NOT_ENABLED") : TEXT("NO_PRIMITIVE_ROOT"));
		return true;
	}
	if (!HasPontoons(Class))
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("This engine's buoyancy component has no BuoyancyData.Pontoons to write."), TEXT("UNSUPPORTED_ENGINE"));
		return true;
	}
	const int32 Count = GetJsonIntField(Payload, TEXT("pontoons"), 4);
	const bool bRadiusSent = Payload->HasField(TEXT("radiusCm"));
	if ((Count != 2 && Count != 4 && Count != 6) || (bRadiusSent && GetJsonNumberField(Payload, TEXT("radiusCm"), 0.0) <= 0.0))
	{
		Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("pontoons is 2, 4 or 6 (sent %d) and radiusCm above 0."), Count), TEXT("INVALID_ARGUMENT"));
		return true;
	}
	if (Body->CalculateMass() <= 0.0)
	{
		Bridge.SendAutomationError(Socket, RequestId, TEXT("The actor's root component has no mass (no collision), so no buoyancy can balance it."), TEXT("NO_MASS"));
		return true;
	}
	const double Submerged = FMath::Clamp(GetJsonNumberField(Payload, TEXT("submerged"), 0.5), 0.05, 0.95);
	// The hull in the root component's own frame; the plugin places pontoons through the component's scale but takes
	// their radius as is, in the level's centimetres, so the radius is sized on the scaled hull and lifted back.
	const FBox Local = Body->CalcBounds(FTransform::Identity).GetBox();
	const FVector Size = Local.GetSize();
	const FVector Scale = Body->GetComponentScale().GetAbs().ComponentMax(FVector(KINDA_SMALL_NUMBER));
	const FVector Scaled = Size * Scale;
	const double Radius = GetJsonNumberField(Payload, TEXT("radiusCm"), FMath::Max(5.0, FMath::Min(0.5 * Scaled.Z, 0.2 * FMath::Min(Scaled.X, Scaled.Y))));
	const double Z = Local.Min.Z + Radius / Scale.Z;
	const double InX = 0.5 * Size.X * 0.7, InY = 0.5 * Size.Y * 0.7;
	const FVector C = Local.GetCenter();
	TArray<FVector> Centres;
	if (Count == 2)
	{
		Centres = {FVector(C.X + InX, C.Y, Z), FVector(C.X - InX, C.Y, Z)};
	}
	else
	{
		Centres = {FVector(C.X + InX, C.Y + InY, Z), FVector(C.X + InX, C.Y - InY, Z), FVector(C.X - InX, C.Y + InY, Z), FVector(C.X - InX, C.Y - InY, Z)};
		if (Count == 6)
		{
			Centres.Append({FVector(C.X, C.Y + InY, Z), FVector(C.X, C.Y - InY, Z)});
		}
	}
	const FScopedTransaction Transaction(NSLOCTEXT("EngineWire", "FitBuoyancy", "Fit Buoyancy"));
	Actor->Modify();
	Body->Modify();
	bool bAdded = false;
	UObject* Buoyancy = FindOrAddBuoyancy(Actor, Class, bAdded);
	Buoyancy->Modify();
	WritePontoons(Buoyancy, Centres, Radius);
	if (GetJsonBoolField(Payload, TEXT("simulate"), true))
	{
		Body->SetSimulatePhysics(true);
	}
	// The coefficient from the pontoons as verify_water reads them (about the estimated centre of mass).
	McpWater::FScene Scene;
	McpWater::Read(World, Scene);
	// The water under it must overlap it, or the plugin never hands its buoyancy the water.
	TArray<FString> CollisionChanged;
	if (const McpWater::FBody* Below = McpWater::Under(Scene, Body->Bounds.Origin))
	{
		CollisionChanged = McpWater::MakeOverlap(Body, *Below);
	}
	McpWater::FFloater* Floater = Scene.Floaters.FindByPredicate([Actor](const McpWater::FFloater& Each) { return Each.Actor == Actor; });
	const double Coefficient = Floater ? McpBuoyancy::CoefficientForDraft(Floater->Pontoons, Floater->MassKg, Submerged * 2.0 * Radius, Scene.GravityCm) : 0.0;
	const UScriptStruct* DataType = nullptr;
	void* Data = const_cast<void*>(McpReflect::Struct(Buoyancy, Buoyancy->GetClass(), TEXT("BuoyancyData"), DataType));
	McpReflect::SetNumber(Data, DataType, TEXT("BuoyancyCoefficient"), Coefficient);
	// The cap the plugin clamps each pontoon's force to must not stop a fully submerged pontoon.
	const double FullForce = Coefficient * McpBuoyancy::CapVolume(Radius, 2.0 * Radius);
	if (McpReflect::Number(Data, DataType, TEXT("MaxBuoyantForce"), 0.0) < FullForce)
	{
		McpReflect::SetNumber(Data, DataType, TEXT("MaxBuoyantForce"), FMath::CeilToDouble(FullForce * 1.25));
	}
	Buoyancy->PostEditChange();
	McpWater::FScene After;
	McpWater::Read(World, After);
	FOptions Options;
	Options.Only.Add(Actor);
	const FVerdict Verdict = Judge(World, After, Options);
	const TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
	Result->SetStringField(TEXT("actor"), McpActorRef(Actor));
	Result->SetBoolField(TEXT("componentAdded"), bAdded);
	Result->SetNumberField(TEXT("pontoons"), Centres.Num());
	Result->SetNumberField(TEXT("radiusCm"), McpRoundTo(Radius, 10.0));
	Result->SetNumberField(TEXT("buoyancyCoefficient"), Coefficient);
	Result->SetNumberField(TEXT("massKg"), Floater ? McpRoundTo(Floater->MassKg, 10.0) : 0.0);
	TArray<TSharedPtr<FJsonValue>> Changed;
	for (const FString& Each : CollisionChanged)
	{
		Changed.Add(MakeShared<FJsonValueString>(Each));
	}
	Result->SetArrayField(TEXT("collisionChanged"), Changed);
	const TSharedPtr<FJsonObject> Proof = MakeShared<FJsonObject>();
	Proof->SetStringField(TEXT("verdict"), Verdict.Problems ? TEXT("problems") : TEXT("ok"));
	Proof->SetArrayField(TEXT("floaters"), Verdict.Floaters);
	Result->SetObjectField(TEXT("verification"), Proof);
	Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("'%s' floats on %d pontoons of %.0f cm, %.0f%% under at rest (BuoyancyCoefficient %.4g); verify_water: %s."),
		*Actor->GetActorLabel(), Centres.Num(), Radius, Submerged * 100.0, Coefficient, Verdict.Problems ? *FString::Join(Verdict.Summary, TEXT(", ")) : TEXT("no problems")), Result);
	return true;
}
} // namespace McpWaterVerify
