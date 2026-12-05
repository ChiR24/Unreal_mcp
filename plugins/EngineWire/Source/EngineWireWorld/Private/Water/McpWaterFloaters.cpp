// Copyright (c) 2025 EngineWire Contributors
//
// verify_water's checks of each actor a buoyancy component floats: whether it simulates, whether its pontoons can hold
// its weight and surround its centre of mass, whether it sits over water and overlaps it, and where it comes to rest.

#include "Water/McpWaterVerify.h"

#include "Components/PrimitiveComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "GameFramework/Actor.h"

namespace McpWaterVerify
{
namespace
{
TSharedPtr<FJsonValue> Problem(const TCHAR* Check, const FString& Text)
{
	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("check"), Check);
	Out->SetStringField(TEXT("text"), Text);
	return MakeShared<FJsonValueObject>(Out);
}
} // namespace

void JudgeFloaters(const McpWater::FScene& Scene, const FOptions& Options, FVerdict& Out)
{
	int32 Sinking = 0, Tipping = 0;
	for (const McpWater::FFloater& Floater : Scene.Floaters)
	{
		if (Options.Only.Num() && !Options.Only.Contains(Floater.Actor))
		{
			continue;
		}
		++Out.Checked;
		TArray<TSharedPtr<FJsonValue>> Problems;
		const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("actor"), McpActorRef(Floater.Actor));
		Entry->SetNumberField(TEXT("pontoons"), Floater.Pontoons.Num());
		Entry->SetNumberField(TEXT("massKg"), McpRoundTo(Floater.MassKg, 10.0));
		Entry->SetNumberField(TEXT("buoyancyCoefficient"), Floater.Coefficient);
		if (!Floater.Body)
		{
			Problems.Add(Problem(TEXT("body"), TEXT("Its root component is no primitive, so the buoyancy has nothing to push.")));
		}
		else if (!Floater.bSimulates)
		{
			Problems.Add(Problem(TEXT("body"), FString::Printf(TEXT("Its root component '%s' does not simulate physics, so buoyancy never moves it."), *Floater.Body->GetName())));
		}
		if (Floater.Pontoons.Num() == 0)
		{
			Problems.Add(Problem(TEXT("pontoons"), TEXT("It has no pontoons, so no force is ever applied.")));
		}
		else if (Floater.MassKg > 0.0)
		{
			const McpBuoyancy::FRest Rest = McpBuoyancy::Rest(Floater.Pontoons, Floater.Coefficient, Floater.MaxForce, Floater.MassKg);
			Entry->SetNumberField(TEXT("weightN"), McpRoundTo(Rest.Weight / 100.0, 10.0));
			Entry->SetNumberField(TEXT("maxLiftN"), McpRoundTo(Rest.MaxForce / 100.0, 10.0));
			Entry->SetBoolField(TEXT("floats"), Rest.bFloats);
			Entry->SetBoolField(TEXT("stable"), Rest.bStable);
			if (!Rest.bFloats)
			{
				++Sinking;
				// The per-pontoon force a half-under rest needs, against the cap the plugin clamps each pontoon's force to.
				double NeedCap = 0.0;
				for (const McpBuoyancy::FPontoon& Pontoon : Floater.Pontoons)
				{
					NeedCap = FMath::Max(NeedCap, Rest.CoefficientToFloat * McpBuoyancy::CapVolume(Pontoon.Radius, Pontoon.Radius));
				}
				const FString Cap = Floater.MaxForce < NeedCap ? FString::Printf(TEXT(", with MaxBuoyantForce at least %.0f (now %.0f)"), NeedCap, Floater.MaxForce) : FString();
				Problems.Add(Problem(TEXT("lift"), FString::Printf(TEXT("It sinks: its pontoons lift at most %.0f N against a weight of %.0f N. BuoyancyCoefficient %.3g would float it half under (now %.3g)%s."),
					Rest.MaxForce / 100.0, Rest.Weight / 100.0, Rest.CoefficientToFloat, Floater.Coefficient, *Cap)));
			}
			else
			{
				Entry->SetNumberField(TEXT("submerged"), McpRoundTo(Rest.Submerged, 100.0));
				Entry->SetNumberField(TEXT("waterLineAboveCentreCm"), McpRoundTo(Rest.WaterLineZ, 10.0));
			}
			if (!Rest.bStable)
			{
				++Tipping;
				Problems.Add(Problem(TEXT("balance"), TEXT("Its pontoons do not surround its centre of mass, so one of them must pull down to balance it: it tips over.")));
			}
			// Where the water is under it, and how far it moves to come to rest there.
			const McpWater::FBody* Under = Scene.Bodies.FindByPredicate([&Floater](const McpWater::FBody& Body) { return McpWater::Covers(Body, Floater.CentreOfMass); });
			if (!Under)
			{
				Problems.Add(Problem(TEXT("water"), TEXT("No water body lies under it, so it falls instead of floating.")));
			}
			else
			{
				const double Surface = McpWater::SurfaceZ(*Under, Floater.CentreOfMass);
				Entry->SetStringField(TEXT("water"), McpActorRef(Under->Actor));
				if (Rest.bFloats)
				{
					const double Settle = Surface - Rest.WaterLineZ - Floater.CentreOfMass.Z;
					Entry->SetNumberField(TEXT("settlesByCm"), McpRoundTo(Settle, 10.0));
				}
			}
		}
		else
		{
			Problems.Add(Problem(TEXT("body"), TEXT("Its body has no mass (no collision), so nothing can be balanced.")));
		}
		// The plugin finds the water only through an overlap event between the two, whatever the pontoons.
		if (const McpWater::FBody* Water = Floater.Body ? Scene.Bodies.FindByPredicate([&Floater](const McpWater::FBody& Body) { return McpWater::Covers(Body, Floater.CentreOfMass); }) : nullptr)
		{
			const McpWater::FContact Contact = McpWater::Contact(Floater.Body, *Water);
			if (!Contact.Collider || !Contact.bWaterOverlapEvents)
			{
				Problems.Add(Problem(TEXT("overlap"), TEXT("The water body under it has no collision that generates overlap events, so no buoyancy is ever told it is in the water.")));
			}
			else if (Contact.Response != ECR_Overlap || !Contact.bBodyQueries)
			{
				const UEnum* Types = StaticEnum<ECollisionChannel>();
				Problems.Add(Problem(TEXT("overlap"), FString::Printf(TEXT("Its collision (object type %s) %s the water's (%s), so the water never tells its buoyancy it is in the water and it sinks; it must overlap it (fit_buoyancy sets that)."),
					*Types->GetDisplayNameTextByValue(Floater.Body->GetCollisionObjectType()).ToString(),
					!Contact.bBodyQueries ? TEXT("takes no part in queries, so it never meets") : Contact.Response == ECR_Block ? TEXT("blocks instead of overlapping") : TEXT("ignores"),
					*Types->GetDisplayNameTextByValue(Contact.Collider->GetCollisionObjectType()).ToString())));
			}
		}
		Entry->SetBoolField(TEXT("ok"), Problems.Num() == 0);
		Entry->SetArrayField(TEXT("problems"), Problems);
		Out.Problems += Problems.Num();
		Out.Floaters.Add(MakeShared<FJsonValueObject>(Entry));
	}
	if (Sinking)
	{
		Out.Summary.Add(FString::Printf(TEXT("%d sinking"), Sinking));
	}
	if (Tipping)
	{
		Out.Summary.Add(FString::Printf(TEXT("%d tipping"), Tipping));
	}
}

FVerdict Judge(UWorld* World, const McpWater::FScene& Scene, const FOptions& Options)
{
	FVerdict Out;
	JudgeBodies(World, Scene, Options, Out);
	JudgeFloaters(Scene, Options, Out);
	return Out;
}
} // namespace McpWaterVerify
