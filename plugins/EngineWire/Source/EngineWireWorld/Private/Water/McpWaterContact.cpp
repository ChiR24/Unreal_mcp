// Copyright (c) 2025 EngineWire Contributors
//
// Whether a floater and the water it sits in overlap, which is the only way the Water plugin hands a buoyancy component
// the water body it is in. Shared by verify_water's floater checks and fit_buoyancy.

#include "Water/McpWaterScene.h"

#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "GameFramework/Actor.h"

namespace McpWater
{
namespace
{
ECollisionResponse Pair(const UPrimitiveComponent* Body, const UPrimitiveComponent* Collider)
{
	const ECollisionResponse A = Body->GetCollisionResponseToChannel(Collider->GetCollisionObjectType());
	const ECollisionResponse B = Collider->GetCollisionResponseToChannel(Body->GetCollisionObjectType());
	return static_cast<ECollisionResponse>(FMath::Min(static_cast<int32>(A), static_cast<int32>(B)));
}

bool Queries(const UPrimitiveComponent* Component)
{
	return CollisionEnabledHasQuery(Component->GetCollisionEnabled());
}
} // namespace

FContact Contact(const UPrimitiveComponent* Body, const FBody& Water)
{
	FContact Out;
	if (!Body || !Water.Actor)
	{
		return Out;
	}
	Out.bBodyQueries = Queries(Body);
	TArray<UPrimitiveComponent*> Colliders;
	Water.Actor->GetComponents(Colliders);
	for (UPrimitiveComponent* Collider : Colliders)
	{
		if (!Queries(Collider))
		{
			continue;
		}
		// Overlap (1) is what is wanted; Block (2) is closer to it than Ignore (0) only in that fixing it is one type away,
		// so rank Overlap first, then Block, then Ignore.
		const ECollisionResponse Response = Pair(Body, Collider);
		const auto Rank = [](ECollisionResponse R) { return R == ECR_Overlap ? 2 : R == ECR_Block ? 1 : 0; };
		if (!Out.Collider || Rank(Response) > Rank(Out.Response))
		{
			Out.Collider = Collider;
			Out.Response = Response;
			Out.bWaterOverlapEvents = Collider->GetGenerateOverlapEvents();
		}
	}
	return Out;
}

TArray<FString> MakeOverlap(UPrimitiveComponent* Body, const FBody& Water)
{
	TArray<FString> Changed;
	const FContact Before = Contact(Body, Water);
	if (!Body || !Before.Collider)
	{
		return Changed;
	}
	const UPrimitiveComponent* Collider = Before.Collider;
	if (Before.Response == ECR_Overlap && Before.bBodyQueries && Body->GetGenerateOverlapEvents())
	{
		return Changed;
	}
	Body->Modify();
	// A static mesh component with its mesh's default collision takes the mesh's settings again whenever it registers
	// (in Play too), so any change here would be lost: it gets collision of its own first.
	if (UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Body); Mesh && Mesh->bUseDefaultCollision)
	{
		Mesh->bUseDefaultCollision = false;
		Changed.Add(TEXT("own collision instead of the mesh's default"));
	}
	if (Collider->GetCollisionResponseToChannel(Body->GetCollisionObjectType()) != ECR_Overlap &&
		Collider->GetCollisionResponseToChannel(ECC_PhysicsBody) == ECR_Overlap)
	{
		// A named profile is re-applied on load, so a prop takes the engine's PhysicsActor profile (object type
		// PhysicsBody, blocking the world); custom collision changes only its object type.
		if (Body->GetCollisionProfileName() != UCollisionProfile::CustomCollisionProfileName)
		{
			Body->SetCollisionProfileName(UCollisionProfile::PhysicsActor_ProfileName);
			Changed.Add(TEXT("profile PhysicsActor"));
		}
		else
		{
			Body->SetCollisionObjectType(ECC_PhysicsBody);
			Changed.Add(TEXT("objectType PhysicsBody"));
		}
	}
	if (Body->GetCollisionResponseToChannel(Collider->GetCollisionObjectType()) == ECR_Ignore)
	{
		Body->SetCollisionResponseToChannel(Collider->GetCollisionObjectType(), ECR_Overlap);
		Changed.Add(TEXT("overlaps the water's object type"));
	}
	if (!Before.bBodyQueries)
	{
		Body->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		Changed.Add(TEXT("collision QueryAndPhysics"));
	}
	if (!Body->GetGenerateOverlapEvents())
	{
		Body->SetGenerateOverlapEvents(true);
		Changed.Add(TEXT("generates overlap events"));
	}
	return Changed;
}
} // namespace McpWater
