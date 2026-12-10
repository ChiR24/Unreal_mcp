// Copyright (c) 2025 EngineWire Contributors
#pragma once

// The JSON reads and rows every Character compiler shares: one definition, so no two files of the pack keep their own.

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Misc/PackageName.h"

namespace McpCharJson
{
/** A number field of O clamped to [Lo, Hi]; Default when it is absent (or O is). */
inline double Number(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, double Default, double Lo, double Hi)
{
	double V = Default;
	if (O.IsValid()) O->TryGetNumberField(Field, V);
	return FMath::Clamp(V, Lo, Hi);
}

/** A string field of O; Default when it is absent or empty. */
inline FString String(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, const TCHAR* Default)
{
	FString S;
	if (O.IsValid()) O->TryGetStringField(Field, S);
	return S.IsEmpty() ? FString(Default) : S;
}

/** A bool field of O; Default when it is absent. */
inline bool Flag(const TSharedPtr<FJsonObject>& O, const TCHAR* Field, bool Default)
{
	bool B = Default;
	if (O.IsValid()) O->TryGetBoolField(Field, B);
	return B;
}

/** V to the nearest Step, for answers. */
inline double RoundTo(double V, double Step = 0.01)
{
	return FMath::RoundToDouble(V / Step) * Step;
}

/** {x, y, z}. */
inline TSharedPtr<FJsonObject> Vec(const FVector3d& V)
{
	TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
	O->SetNumberField(TEXT("x"), V.X);
	O->SetNumberField(TEXT("y"), V.Y);
	O->SetNumberField(TEXT("z"), V.Z);
	return O;
}

/** A rule's row: what it checked, how many failed, and what that means. */
inline TSharedPtr<FJsonObject> Rule(int32 Checked, int32 Failed, const FString& Text)
{
	TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
	R->SetNumberField(TEXT("checked"), Checked);
	R->SetNumberField(TEXT("failed"), Failed);
	R->SetStringField(TEXT("text"), Text);
	return R;
}

/** The asset path a compiler writes: O's outputPath as a full /Game path, or a folder (ending in /) with DefaultName;
 *  absent, DefaultFolder + DefaultName. Generated assets go to the project, never to engine or plugin content. */
inline bool OutputPath(const TSharedPtr<FJsonObject>& O, const TCHAR* DefaultFolder, const TCHAR* DefaultName, FString& Out, FString& Why)
{
	FString Path = String(O, TEXT("outputPath"), DefaultFolder);
	if (Path.EndsWith(TEXT("/"))) Path += DefaultName;
	if (Path.Contains(TEXT("."))) Path = Path.Left(Path.Find(TEXT(".")));
	if (!Path.StartsWith(TEXT("/Game/")))
	{
		Why = FString::Printf(TEXT("outputPath %s is not under /Game: generated assets are written to the project, never to engine or plugin content"), *Path);
		return false;
	}
	if (!FPackageName::IsValidLongPackageName(Path))
	{
		Why = FString::Printf(TEXT("outputPath %s is not a valid package path"), *Path);
		return false;
	}
	Out = Path;
	return true;
}
} // namespace McpCharJson
