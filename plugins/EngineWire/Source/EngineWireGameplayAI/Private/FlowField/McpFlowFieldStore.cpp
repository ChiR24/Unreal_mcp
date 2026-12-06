// Copyright (c) 2025 EngineWire Contributors

#include "FlowField/McpFlowFieldStore.h"

#include "Common/McpActorStore.h"

#include "Engine/World.h"
#include "UObject/UnrealType.h"

namespace McpFlowFieldStore
{
namespace
{
constexpr double Far = TNumericLimits<double>::Max();

template <typename T>
T* Prop(const UClass* Class, const TCHAR* Name)
{
	return Class ? FindFProperty<T>(Class, Name) : nullptr;
}

bool ReadVector(const UObject* Object, const TCHAR* Name, FVector& Out)
{
	const FStructProperty* Property = Prop<FStructProperty>(Object->GetClass(), Name);
	if (!Property || Property->Struct != TBaseStructure<FVector>::Get())
	{
		return false;
	}
	Out = *Property->ContainerPtrToValuePtr<FVector>(Object);
	return true;
}

} // namespace

// The filter is kept as a tag on the field actor: the recipe's variables are the field's, the filter is how it was read.
const TCHAR* const FilterTag = TEXT("EngineWire.FlowFilter=");

bool Read(const AActor* Field, FStored& Out, FString& Error)
{
	for (const FName& Tag : Field->Tags)
	{
		const FString Text = Tag.ToString();
		Out.Filter = Text.StartsWith(FilterTag) ? Text.RightChop(FCString::Strlen(FilterTag)) : Out.Filter;
	}
	UObject* Object = const_cast<AActor*>(Field);
	double Width = 0.0, Height = 0.0;
	if (!ReadVector(Object, TEXT("FlowOrigin"), Out.Origin) || !McpActorStore::Number(Object, TEXT("FlowCellCm"), Out.CellCm) ||
		!McpActorStore::Number(Object, TEXT("FlowWidth"), Width) || !McpActorStore::Number(Object, TEXT("FlowHeight"), Height) ||
		!McpActorStore::Array<FVector>(Object, TEXT("FlowDirections"), &Out.Directions, nullptr) || !McpActorStore::Array<double>(Object, TEXT("FlowArrival"), &Out.Arrival, nullptr) ||
		!McpActorStore::Array<FVector>(Object, TEXT("FlowGoals"), &Out.Goals, nullptr))
	{
		Error = FString::Printf(TEXT("%s has no FlowField behaviour (generate_flow_field makes one)."), *Field->GetActorLabel());
		return false;
	}
	Out.Size = FIntPoint(static_cast<int32>(Width), static_cast<int32>(Height));
	const int64 Num = static_cast<int64>(Out.Size.X) * Out.Size.Y;
	if (Out.CellCm <= 0.0 || Num <= 0 || Out.Directions.Num() != Num || Out.Arrival.Num() != Num)
	{
		Error = FString::Printf(TEXT("%s holds no field: %d x %d cells of %.0f cm with %d directions and %d arrivals."), *Field->GetActorLabel(),
			Out.Size.X, Out.Size.Y, Out.CellCm, Out.Directions.Num(), Out.Arrival.Num());
		return false;
	}
	return true;
}

void Write(AActor* Field, const McpFlowFieldNav::FNavGrid& Nav, const McpFlowField::FFlow& Solved, const TArray<FVector>& Goals, const FString& Filter)
{
	Field->Modify();
	Field->Tags.RemoveAll([](const FName& Tag) { return Tag.ToString().StartsWith(FilterTag); });
	if (!Filter.IsEmpty())
	{
		Field->Tags.Add(FName(*(FilterTag + Filter)));
	}
	const int32 Num = Nav.Grid.Num();
	TArray<FVector> Directions;
	TArray<double> Arrival;
	Directions.SetNum(Num);
	Arrival.SetNum(Num);
	for (int32 Cell = 0; Cell < Num; ++Cell)
	{
		Directions[Cell] = FVector(Solved.Direction[Cell].X, Solved.Direction[Cell].Y, 0.0);
		Arrival[Cell] = Solved.Arrival[Cell] < Far ? Solved.Arrival[Cell] : -1.0;  // open cells, and the fringe round them (Fringe)
	}
	if (const FStructProperty* Origin = Prop<FStructProperty>(Field->GetClass(), TEXT("FlowOrigin")))
	{
		*Origin->ContainerPtrToValuePtr<FVector>(Field) = Nav.Origin;
	}
	McpActorStore::SetNumber(Field, TEXT("FlowCellCm"), Nav.Grid.CellCm);
	McpActorStore::SetNumber(Field, TEXT("FlowWidth"), Nav.Grid.Width);
	McpActorStore::SetNumber(Field, TEXT("FlowHeight"), Nav.Grid.Height);
	McpActorStore::Array<FVector>(Field, TEXT("FlowDirections"), nullptr, &Directions);
	McpActorStore::Array<double>(Field, TEXT("FlowArrival"), nullptr, &Arrival);
	McpActorStore::Array<FVector>(Field, TEXT("FlowGoals"), nullptr, &Goals);
	Field->MarkPackageDirty();
}

McpFlowField::FFlow AsField(const FStored& Stored, const McpFlowField::FGrid& Grid)
{
	McpFlowField::FFlow Field;
	const int32 Num = Grid.Num();
	Field.Arrival.Init(Far, Num);
	Field.Next.Init(INDEX_NONE, Num);
	Field.Direction.Init(FVector2f::ZeroVector, Num);
	for (int32 Cell = 0; Cell < Num && Cell < Stored.Arrival.Num(); ++Cell)
	{
		Field.Arrival[Cell] = Stored.Arrival[Cell] >= 0.0 ? Stored.Arrival[Cell] : Far;
		const FVector2D Heading(Stored.Directions[Cell].X, Stored.Directions[Cell].Y);
		if (Heading.SizeSquared() < 0.25 || !Grid.Open(Cell))
		{
			continue;  // a blocked cell's heading is the fringe's way back (McpFlowField::Fringe), not a step to prove
		}
		// The solver's own rounding of a heading to one of the 8 neighbours (McpFlowField.cpp, Steer).
		const FVector2D Unit = Heading.GetSafeNormal();
		const int32 Dx = FMath::RoundToInt(Unit.X * 1.0824), Dy = FMath::RoundToInt(Unit.Y * 1.0824);
		const int32 X = Cell % Grid.Width + Dx, Y = Cell / Grid.Width + Dy;
		if ((Dx || Dy) && X >= 0 && Y >= 0 && X < Grid.Width && Y < Grid.Height)
		{
			Field.Next[Cell] = Y * Grid.Width + X;
			Field.Direction[Cell] = FVector2f(Unit);
		}
	}
	return Field;
}

} // namespace McpFlowFieldStore
