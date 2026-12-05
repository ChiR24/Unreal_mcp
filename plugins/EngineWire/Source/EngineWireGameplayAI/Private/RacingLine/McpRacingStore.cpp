// Copyright (c) 2025 EngineWire Contributors

#include "RacingLine/McpRacingTrack.h"

#include "Common/McpActorStore.h"

#include "Components/SplineComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "UObject/UnrealType.h"

namespace McpRacingStore
{
namespace
{
const FName SplineName(TEXT("RacingSpline"));

USplineComponent* Spline(const AActor* LineActor)
{
	TArray<USplineComponent*> Splines;
	LineActor->GetComponents(Splines);
	for (USplineComponent* Each : Splines)
	{
		if (Each->GetFName() == SplineName || Each->GetName().StartsWith(SplineName.ToString()))
		{
			return Each;
		}
	}
	return Splines.Num() ? Splines[0] : nullptr;
}

const FArrayProperty* SpeedsProperty(const UClass* Class, const TCHAR* Name = TEXT("RacingSpeeds"))
{
	const FArrayProperty* Property = FindFProperty<FArrayProperty>(Class, Name);
	const FNumericProperty* Inner = Property ? CastField<FNumericProperty>(Property->Inner) : nullptr;
	return Inner && Inner->IsFloatingPoint() ? Property : nullptr;
}
} // namespace

bool WriteFloats(UObject* Object, const TCHAR* Name, const TArray<double>& Values)
{
	const FArrayProperty* Property = Object ? SpeedsProperty(Object->GetClass(), Name) : nullptr;
	if (!Property)
	{
		return false;
	}
	const FNumericProperty* Inner = CastField<FNumericProperty>(Property->Inner);
	FScriptArrayHelper Helper(Property, Property->ContainerPtrToValuePtr<void>(Object));
	Helper.Resize(Values.Num());
	for (int32 I = 0; I < Values.Num(); ++I)
	{
		Inner->SetFloatingPointPropertyValue(Helper.GetRawPtr(I), Values[I]);
	}
	return true;
}

UBlueprint* LineBlueprint(const FString& Path, FString& Error)
{
	UBlueprint* Blueprint = McpActorStore::ActorBlueprint(Path, TEXT("a racing line"), Error);
	if (!Blueprint)
	{
		return nullptr;
	}
	USimpleConstructionScript* Scs = Blueprint->SimpleConstructionScript;
	if (!Scs->FindSCSNode(SplineName))
	{
		Blueprint->Modify();
		USCS_Node* Node = Scs->CreateNode(USplineComponent::StaticClass(), SplineName);
		const TArray<USCS_Node*>& Roots = Scs->GetRootNodes();
		if (Roots.Num())
		{
			Roots[0]->AddChildNode(Node);
		}
		else
		{
			Scs->AddNode(Node);
		}
		// Compiled now, so the component is a variable of the class before a recipe reads it.
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
	}
	return Blueprint;
}

void Write(AActor* LineActor, const McpRacingTrack::FRead& Read, const McpRacingLine::FLine& Line)
{
	LineActor->Modify();
	USplineComponent* Component = Spline(LineActor);
	if (Component)
	{
		Component->Modify();
		Component->ClearSplinePoints(false);
		for (int32 I = 0; I < Line.Points.Num(); ++I)
		{
			Component->AddSplinePoint(McpRacingTrack::At(Read, Line, I), ESplineCoordinateSpace::World, false);
			Component->SetSplinePointType(I, ESplinePointType::CurveClamped, false);
		}
		Component->SetClosedLoop(true, false);
		// The spline is a Blueprint component: without this flag ("Override Construction Script", what the spline editor
		// sets) the construction script rerun on load or recompile put back the Blueprint's own two-point spline, and the
		// saved line was lost: a driver in the reloaded level steered for a point beside the origin.
		Component->bSplineHasBeenEdited = true;
		Component->UpdateSpline();
	}
	WriteFloats(LineActor, TEXT("RacingSpeeds"), Line.Speed);
	WriteFloats(LineActor, TEXT("RacingPedals"), Line.Pedal);
	if (const FNumericProperty* Lap = FindFProperty<FNumericProperty>(LineActor->GetClass(), TEXT("RacingLapSeconds")))
	{
		Lap->SetFloatingPointPropertyValue(Lap->ContainerPtrToValuePtr<void>(LineActor), Line.LapSeconds);
	}
	LineActor->MarkPackageDirty();
}

bool Read(const AActor* LineActor, TArray<FVector>& Points, TArray<double>& Speeds, FString& Error)
{
	const USplineComponent* Component = Spline(LineActor);
	if (!Component || Component->GetNumberOfSplinePoints() < 3)
	{
		Error = FString::Printf(TEXT("%s holds no line: it has no spline of 3 or more points."), *LineActor->GetActorLabel());
		return false;
	}
	for (int32 I = 0; I < Component->GetNumberOfSplinePoints(); ++I)
	{
		Points.Add(Component->GetLocationAtSplinePoint(I, ESplineCoordinateSpace::World));
	}
	Speeds.Reset();
	if (const FArrayProperty* Property = SpeedsProperty(LineActor->GetClass()))
	{
		const FNumericProperty* Inner = CastField<FNumericProperty>(Property->Inner);
		FScriptArrayHelper Helper(Property, Property->ContainerPtrToValuePtr<void>(const_cast<AActor*>(LineActor)));
		for (int32 I = 0; I < Helper.Num(); ++I)
		{
			Speeds.Add(Inner->GetFloatingPointPropertyValue(Helper.GetRawPtr(I)));
		}
	}
	return true;
}
} // namespace McpRacingStore
