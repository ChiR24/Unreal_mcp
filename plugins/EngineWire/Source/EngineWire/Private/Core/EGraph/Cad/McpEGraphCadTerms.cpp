// Copyright (c) 2025 EngineWire Contributors
//
// CAD terms (Public/McpEGraphCad.h): the input set, reading instances back out of e-classes, and evaluating a program.

#include "McpEGraphCad.h"

#include "Core/EGraph/Cad/McpEGraphCadDetail.h"

namespace McpEGraphCadDetail
{
FMcpTerm VecTerm(const FVector& V)
{
	return FMcpTerm::Make(Vec3, {FMcpTerm::Num(V.X), FMcpTerm::Num(V.Y), FMcpTerm::Num(V.Z)});
}

bool ReadVec(const FMcpEGraph& Graph, FMcpEClassId Class, FVector& Out)
{
	for (const FMcpENode& Node : Graph.Class(Class).Nodes)
	{
		if (Node.Op != Vec3 || Node.Children.Num() != 3)
		{
			continue;
		}
		const FMcpEClassData& X = Graph.Data(Node.Children[0]);
		const FMcpEClassData& Y = Graph.Data(Node.Children[1]);
		const FMcpEClassData& Z = Graph.Data(Node.Children[2]);
		if (X.bConst && Y.bConst && Z.bConst && X.Const.Num() == 1 && Y.Const.Num() == 1 && Z.Const.Num() == 1)
		{
			Out = FVector(X.Const[0], Y.Const[0], Z.Const[0]);
			return true;
		}
	}
	return false;
}

namespace
{
// The (Op (Vec3) child) node of Class: its vector and its child's class.
bool ReadStep(const FMcpEGraph& Graph, FMcpEClassId Class, FName Op, FVector& OutVec, FMcpEClassId& OutVecClass, FMcpEClassId& OutChild)
{
	for (const FMcpENode& Node : Graph.Class(Class).Nodes)
	{
		if (Node.Op == Op && Node.Children.Num() == 2 && ReadVec(Graph, Node.Children[0], OutVec))
		{
			OutVecClass = Graph.Find(Node.Children[0]);
			OutChild = Graph.Find(Node.Children[1]);
			return true;
		}
	}
	return false;
}
} // namespace

bool ReadInstance(const FMcpEGraph& Graph, FMcpEClassId Class, FInstanceView& Out)
{
	Out.Class = Graph.Find(Class);
	FMcpCadInstance& V = Out.Value;
	if (!ReadStep(Graph, Out.Class, Translate, V.Position, Out.PClass, Out.RotateClass)
		|| !ReadStep(Graph, Out.RotateClass, Rotate, V.Rotation, Out.RClass, Out.ScaleClass)
		|| !ReadStep(Graph, Out.ScaleClass, Scale, V.Scale, Out.SClass, Out.MeshClass))
	{
		return false;
	}
	for (const FMcpENode& Node : Graph.Class(Out.MeshClass).Nodes)
	{
		if (Node.Op == Mesh && Node.Children.Num() == 1)
		{
			for (const FMcpENode& Name : Graph.Class(Node.Children[0]).Nodes)
			{
				if (Name.IsSym())
				{
					V.Mesh = Name.Atom;
					return true;
				}
			}
		}
	}
	return false;
}

bool ReadInstances(const FMcpEGraph& Graph, const FMcpENode& Node, TArray<FInstanceView>& Out)
{
	Out.Reset();
	for (FMcpEClassId Child : Node.Children)
	{
		if (!ReadInstance(Graph, Child, Out.AddDefaulted_GetRef()))
		{
			return false;
		}
	}
	return Out.Num() > 0;
}

double AngleBetween(const FVector& A, const FVector& B)
{
	const FQuat QA = FRotator(A.X, A.Y, A.Z).Quaternion();
	const FQuat QB = FRotator(B.X, B.Y, B.Z).Quaternion();
	return FMath::RadiansToDegrees(QA.AngularDistance(QB));
}
} // namespace McpEGraphCadDetail

FMcpTerm McpCadTerm(TConstArrayView<FMcpCadInstance> Instances)
{
	// Using-declarations, not a using-directive: a directive would put the operator names beside the global ones
	// (RenderCore's Translate functions, which projects on an older include order see here) and make them ambiguous.
	using McpEGraphCadDetail::Mesh;
	using McpEGraphCadDetail::Rotate;
	using McpEGraphCadDetail::Scale;
	using McpEGraphCadDetail::Translate;
	using McpEGraphCadDetail::Union;
	using McpEGraphCadDetail::VecTerm;
	TArray<FMcpTerm> Children;
	for (const FMcpCadInstance& Instance : Instances)
	{
		const FMcpTerm MeshTerm = FMcpTerm::Make(Mesh, {FMcpTerm::Sym(Instance.Mesh)});
		Children.Add(FMcpTerm::Make(Translate, {VecTerm(Instance.Position),
			FMcpTerm::Make(Rotate, {VecTerm(Instance.Rotation), FMcpTerm::Make(Scale, {VecTerm(Instance.Scale), MeshTerm})})}));
	}
	return FMcpTerm::Make(Union, MoveTemp(Children));
}

namespace McpEGraphCadDetail
{
namespace
{
struct FPlaced
{
	FName Mesh;
	FTransform Transform;
};

bool Vector(const FMcpTerm& Term, FVector& Out)
{
	if (Term.Op != Vec3 || Term.Children.Num() != 3 || !Term.Children[0].IsNum() || !Term.Children[1].IsNum() || !Term.Children[2].IsNum())
	{
		return false;
	}
	Out = FVector(Term.Children[0].Value, Term.Children[1].Value, Term.Children[2].Value);
	return true;
}

// Places every instance of Term after Outer (child first, then the step that holds it: A * B applies A, then B).
bool Place(const FMcpTerm& Term, TArray<FPlaced>& Out, FString& Error);

bool Apply(FName Op, const FVector& V, const FMcpTerm& Child, TArray<FPlaced>& Out, FString& Error)
{
	TArray<FPlaced> Inner;
	if (!Place(Child, Inner, Error))
	{
		return false;
	}
	const FTransform Step = Op == Translate ? FTransform(V) : Op == Rotate ? FTransform(FRotator(V.X, V.Y, V.Z).Quaternion())
		: FTransform(FQuat::Identity, FVector::ZeroVector, V);
	for (FPlaced& Item : Inner)
	{
		if (Op == Scale && !V.Equals(FVector(V.X)) && !Item.Transform.GetRotation().IsIdentity(1e-9))
		{
			Error = TEXT("a non-uniform scale over a rotated part is not one transform");
			return false;
		}
		Item.Transform = Item.Transform * Step;
		Out.Add(Item);
	}
	return true;
}

bool Place(const FMcpTerm& Term, TArray<FPlaced>& Out, FString& Error)
{
	FVector V;
	if (Term.Op == Mesh && Term.Children.Num() == 1 && Term.Children[0].IsSym())
	{
		Out.Add({Term.Children[0].Atom, FTransform::Identity});
		return true;
	}
	if ((Term.Op == Translate || Term.Op == Rotate || Term.Op == Scale) && Term.Children.Num() == 2 && Vector(Term.Children[0], V))
	{
		return Apply(Term.Op, V, Term.Children[1], Out, Error);
	}
	if (Term.Op == Union)
	{
		for (const FMcpTerm& Child : Term.Children)
		{
			if (!Place(Child, Out, Error))
			{
				return false;
			}
		}
		return true;
	}
	const int32 Lists = Term.Op == MapT ? 1 : Term.Op == MapTR ? 2 : Term.Op == MapTRS ? 3 : 0;
	if (Lists == 0 || Term.Children.Num() != Lists + 1)
	{
		Error = FString::Printf(TEXT("not a CAD term: %s"), *Term.ToString().Left(200));
		return false;
	}
	TArray<FVector> Values[3];
	for (int32 Index = 0; Index < Lists; ++Index)
	{
		if (!EvaluateList(Term.Children[Index], Values[Index], Error) || Values[Index].Num() != Values[0].Num())
		{
			Error = Error.IsEmpty() ? TEXT("the lists of a map differ in length") : Error;
			return false;
		}
	}
	const FName Steps[] = {Translate, Rotate, Scale};
	for (int32 Item = 0; Item < Values[0].Num(); ++Item)
	{
		// Innermost first: (Translate P_i (Rotate R_i (Scale S_i body))).
		FMcpTerm Built = Term.Children[Lists];
		for (int32 Index = Lists - 1; Index >= 0; --Index)
		{
			Built = FMcpTerm::Make(Steps[Index], {VecTerm(Values[Index][Item]), MoveTemp(Built)});
		}
		if (!Place(Built, Out, Error))
		{
			return false;
		}
	}
	return true;
}
} // namespace
} // namespace McpEGraphCadDetail

bool McpCadEvaluate(const FMcpTerm& Program, TArray<FMcpCadInstance>& OutInstances, FString& OutError)
{
	using McpEGraphCadDetail::FPlaced;
	using McpEGraphCadDetail::Place;
	TArray<FPlaced> Placed;
	if (!Place(Program, Placed, OutError))
	{
		return false;
	}
	OutInstances.Reset();
	for (const FPlaced& Item : Placed)
	{
		const FRotator R = Item.Transform.Rotator();
		OutInstances.Add({Item.Mesh, Item.Transform.GetLocation(), FVector(R.Pitch, R.Yaw, R.Roll), Item.Transform.GetScale3D()});
	}
	return true;
}
