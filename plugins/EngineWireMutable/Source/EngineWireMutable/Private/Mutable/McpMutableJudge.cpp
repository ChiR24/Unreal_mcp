// Copyright (c) 2025 EngineWire Contributors
//
// verify_customizable_object's plan and verdict: which instances to generate (the default, each option alone, then
// pairs of options), and what their outcomes mean.

#include "Mutable/McpMutable.h"

#include "Dom/JsonObject.h"
#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpMutable
{
namespace
{
FString Describe(const TArray<FChoice>& Choices, const TArray<int32>& Picks, const TArray<int32>* Only = nullptr)
{
	TArray<FString> Parts;
	for (int32 Choice = 0; Choice < Choices.Num(); ++Choice)
	{
		if (!Only || Only->Contains(Choice))
		{
			Parts.Add(FString::Printf(TEXT("%s=%s"), *Choices[Choice].Name, *Choices[Choice].Options[Picks[Choice]]));
		}
	}
	return Parts.IsEmpty() ? FString(TEXT("default")) : FString::Join(Parts, TEXT(", "));
}
} // namespace

TArray<TArray<int32>> PlanSweep(const TArray<FChoice>& Choices, int32 MaxInstances, int32& OutPairs, int32& OutCoveredPairs)
{
	TArray<int32> Defaults;
	for (const FChoice& Choice : Choices)
	{
		Defaults.Add(FMath::Clamp(Choice.Default, 0, FMath::Max(Choice.Options.Num() - 1, 0)));
	}
	TArray<TArray<int32>> Plan = {Defaults};
	for (int32 Choice = 0; Choice < Choices.Num(); ++Choice)
	{
		for (int32 Option = 0; Option < Choices[Choice].Options.Num() && Plan.Num() < MaxInstances; ++Option)
		{
			if (Option != Defaults[Choice])
			{
				TArray<int32> Picks = Defaults;
				Picks[Choice] = Option;
				Plan.Add(Picks);
			}
		}
	}
	// Pairs of options of two choices, each covered once some instance holds both.
	const auto Covered = [&Plan](int32 A, int32 OptionA, int32 B, int32 OptionB)
	{
		return Plan.ContainsByPredicate([&](const TArray<int32>& Picks) { return Picks[A] == OptionA && Picks[B] == OptionB; });
	};
	OutPairs = OutCoveredPairs = 0;
	for (int32 A = 0; A < Choices.Num(); ++A)
		for (int32 B = A + 1; B < Choices.Num(); ++B)
			for (int32 OptionA = 0; OptionA < Choices[A].Options.Num(); ++OptionA)
				for (int32 OptionB = 0; OptionB < Choices[B].Options.Num(); ++OptionB)
				{
					++OutPairs;
					if (!Covered(A, OptionA, B, OptionB) && Plan.Num() < MaxInstances)
					{
						TArray<int32> Picks = Defaults;
						Picks[A] = OptionA;
						Picks[B] = OptionB;
						Plan.Add(Picks);
					}
					OutCoveredPairs += Covered(A, OptionA, B, OptionB) ? 1 : 0;
				}
	return Plan;
}

TSharedPtr<FJsonObject> Judge(const TArray<FChoice>& Choices, const TArray<FOutcome>& Outcomes, const FBudget& Budget, const TArray<FString>& CompileErrors,
	const TArray<FString>& CompileWarnings, const TArray<FString>& Unswept, int32 Pairs, int32 CoveredPairs)
{
	TArray<FString> Failed, Empty, Dead, Over, Slow;
	TArray<TSharedPtr<FJsonValue>> Rows;
	const FOutcome* Default = Outcomes.IsEmpty() ? nullptr : &Outcomes[0];
	for (const FOutcome& Outcome : Outcomes)
	{
		const FString Where = Describe(Choices, Outcome.Picks);
		const bool bMade = Outcome.Result == TEXT("Success") || Outcome.Result == TEXT("Warning");
		if (!bMade)
		{
			Failed.Add(FString::Printf(TEXT("%s: %s"), *Where, *Outcome.Result));
		}
		else if (Outcome.Triangles == 0)
		{
			Empty.Add(Where);
		}
		// An instance one option away from the default that looks just like it: that option changes nothing.
		TArray<int32> Changed;
		for (int32 Choice = 0; Default && Choice < Choices.Num(); ++Choice)
		{
			if (Outcome.Picks[Choice] != Default->Picks[Choice])
			{
				Changed.Add(Choice);
			}
		}
		if (bMade && Default && Changed.Num() == 1 && Outcome.Look == Default->Look)
		{
			Dead.Add(FString::Printf(TEXT("%s looks the same as %s"), *Describe(Choices, Outcome.Picks, &Changed), *Describe(Choices, Default->Picks, &Changed)));
		}
		TArray<FString> Broken;
		if (Budget.MaxTriangles > 0 && Outcome.Triangles > Budget.MaxTriangles) Broken.Add(FString::Printf(TEXT("%d triangles"), Outcome.Triangles));
		if (Budget.MaxBones > 0 && Outcome.Bones > Budget.MaxBones) Broken.Add(FString::Printf(TEXT("%d bones"), Outcome.Bones));
		if (Budget.MaxMaterials > 0 && Outcome.Materials > Budget.MaxMaterials) Broken.Add(FString::Printf(TEXT("%d materials"), Outcome.Materials));
		if (!Broken.IsEmpty())
		{
			Over.Add(FString::Printf(TEXT("%s: %s"), *Where, *FString::Join(Broken, TEXT(", "))));
		}
		if (Outcome.Milliseconds > Budget.SlowMs)
		{
			Slow.Add(FString::Printf(TEXT("%s: %.0f ms"), *Where, Outcome.Milliseconds));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("instance"), Where);
		Row->SetStringField(TEXT("result"), Outcome.Result);
		Row->SetNumberField(TEXT("triangles"), Outcome.Triangles);
		Row->SetNumberField(TEXT("vertices"), Outcome.Vertices);
		Row->SetNumberField(TEXT("bones"), Outcome.Bones);
		Row->SetNumberField(TEXT("materials"), Outcome.Materials);
		Row->SetNumberField(TEXT("ms"), FMath::RoundToDouble(Outcome.Milliseconds));
		Row->SetStringField(TEXT("look"), Outcome.Look);
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	McpFindings::Finding(Problems, TEXT("compile_failed"), CompileErrors.Num(), TEXT("The object does not compile: no instance can be made until these are fixed."), CompileErrors);
	McpFindings::Finding(Problems, TEXT("generation_failed"), Failed.Num(), TEXT("Instances Mutable failed to generate: players picking these get no character."), Failed);
	McpFindings::Finding(Problems, TEXT("empty_mesh"), Empty.Num(), TEXT("Instances generated with no triangles: the character is invisible."), Empty);
	McpFindings::Finding(Problems, TEXT("dead_option"), Dead.Num(), TEXT("Options that change nothing from the default: the choice is offered but does nothing."), Dead);
	McpFindings::Finding(Problems, TEXT("over_budget"), Over.Num(), TEXT("Instances over the triangle, bone or material budget."), Over);
	McpFindings::Finding(Notes, TEXT("compile_warnings"), CompileWarnings.Num(), TEXT("The compiler warned."), CompileWarnings);
	McpFindings::Finding(Notes, TEXT("slow_update"), Slow.Num(), FString::Printf(TEXT("Instances that took over %.0f ms to generate."), Budget.SlowMs), Slow);
	McpFindings::Finding(Notes, TEXT("unswept"), Unswept.Num(), TEXT("Parameters with no options to step through (floats, colours, textures, meshes): left at their defaults."), Unswept);
	McpFindings::Finding(Notes, TEXT("pairs_not_covered"), Pairs - CoveredPairs, FString::Printf(TEXT("%d of %d option pairs were not generated together (raise maxInstances)."), Pairs - CoveredPairs, Pairs));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	// No problem among what was generated says nothing of the pairs that were not.
	Out->SetStringField(TEXT("verdict"), !Problems.IsEmpty() ? TEXT("problems") : CoveredPairs < Pairs ? TEXT("partial") : TEXT("ok"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	TArray<TSharedPtr<FJsonValue>> ChoiceRows;
	for (const FChoice& Choice : Choices)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("parameter"), Choice.Name);
		Row->SetStringField(TEXT("type"), Choice.bBool ? TEXT("bool") : TEXT("enum"));
		TArray<TSharedPtr<FJsonValue>> Options;
		for (const FString& Option : Choice.Options)
		{
			Options.Add(MakeShared<FJsonValueString>(Option));
		}
		Row->SetArrayField(TEXT("options"), Options);
		Row->SetStringField(TEXT("default"), Choice.Options.IsValidIndex(Choice.Default) ? Choice.Options[Choice.Default] : FString());
		ChoiceRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("choices"), ChoiceRows);
	Out->SetNumberField(TEXT("instances"), Outcomes.Num());
	Out->SetNumberField(TEXT("optionPairs"), Pairs);
	Out->SetNumberField(TEXT("pairsCovered"), CoveredPairs);
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}
} // namespace McpMutable
