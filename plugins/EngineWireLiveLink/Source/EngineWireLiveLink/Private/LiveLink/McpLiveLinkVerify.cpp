// Copyright (c) 2025 EngineWire Contributors
//
// manage_sequence verify_live_link: the checks on the gathered subjects and bindings. A binding fails when nothing
// would reach its target (the subject is missing, off, silent, or not readable in the binding's role, or the
// component has no controller or target), and when frames do reach it but the target does not sit where the latest
// frame puts it (not_following, measured where the controller runs: in Play, or in the editor when it updates there).

#include "LiveLink/McpLiveLink.h"

#include "Foundation/BridgeHelpers/Responses/McpFindings.h"

namespace McpLiveLink
{
namespace
{
constexpr double FollowCm = 1.0;
constexpr double FollowDeg = 0.5;
} // namespace

FString ShortRole(const FString& ClassName)
{
	FString Short = ClassName;
	Short.RemoveFromStart(TEXT("LiveLink"));
	Short.RemoveFromEnd(TEXT("Role"));
	return Short;
}

FString RoleClassName(const FString& Short)
{
	return TEXT("LiveLink") + Short + TEXT("Role");
}

TSharedPtr<FJsonObject> Verify(const TArray<FSubject>& Subjects, const TArray<FBinding>& Bindings, const TArray<FString>& PresetSubjects, bool bPlaying)
{
	using McpFindings::Finding;
	TMap<FString, TArray<FString>> At;
	const auto Add = [&At](const TCHAR* Check, const FString& Place) { At.FindOrAdd(Check).Add(Place); };
	TMap<FString, const FSubject*> ByName;
	for (const FSubject& Subject : Subjects)
	{
		// Two sources may send one name; the one switched on is what a component gets.
		if (Subject.bEnabled || !ByName.Contains(Subject.Name))
		{
			ByName.Add(Subject.Name, &Subject);
		}
	}
	TSet<FString> Bound;
	TMap<FString, TSet<FString>> DrivenBy;  // target path -> controller components driving it
	TArray<TSharedPtr<FJsonValue>> Rows;
	for (const FBinding& Binding : Bindings)
	{
		const FString Where = Binding.Actor + TEXT(".") + Binding.Component;
		const FString With = FString::Printf(TEXT("%s (%s as %s)"), *Where, *Binding.Subject, *Binding.Role);
		Bound.Add(Binding.Subject);
		const FSubject* const* Found = ByName.Find(Binding.Subject);
		const FSubject* Subject = Found ? *Found : nullptr;
		if (!Subject)
		{
			Add(TEXT("unknown_subject"), With);
		}
		else if (!Subject->Roles.Contains(Binding.Role))
		{
			Add(TEXT("role_unsupported"), FString::Printf(TEXT("%s (the subject is %s)"), *With, *Subject->Role));
		}
		else if (!Subject->bEnabled)
		{
			Add(TEXT("disabled_subject"), With);
		}
		else if (!Subject->bSourceAlive)
		{
			Add(TEXT("dead_source"), FString::Printf(TEXT("%s (%s)"), *With, *Subject->Source));
		}
		else if (!Subject->bHasData)
		{
			Add(TEXT("no_data"), With);
		}
		if (Binding.Controller.IsEmpty())
		{
			Add(TEXT("no_controller"), With);
		}
		else if (Binding.Target.IsEmpty())
		{
			Add(TEXT("no_target"), FString::Printf(TEXT("%s (%s)"), *With, *Binding.Controller));
		}
		else
		{
			DrivenBy.FindOrAdd(Binding.TargetPath).Add(Where);
		}
		if (!Binding.bEvaluate)
		{
			Add(TEXT("not_evaluating"), Where);
		}
		else if (!bPlaying && !Binding.bUpdateInEditor)
		{
			Add(TEXT("editor_update_off"), Where);
		}
		if (Binding.bFollowChecked && (Binding.ErrorCm > FollowCm || Binding.ErrorDeg > FollowDeg))
		{
			Add(TEXT("not_following"), FString::Printf(TEXT("%s: %s is %.1f cm and %.1f deg from the latest frame"), *With, *Binding.Target, Binding.ErrorCm, Binding.ErrorDeg));
		}
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("actor"), Binding.Actor);
		Row->SetStringField(TEXT("component"), Binding.Component);
		Row->SetStringField(TEXT("subject"), Binding.Subject);
		Row->SetStringField(TEXT("role"), Binding.Role);
		Row->SetStringField(TEXT("controller"), Binding.Controller);
		Row->SetStringField(TEXT("target"), Binding.Target);
		if (Binding.bFollowChecked)
		{
			Row->SetNumberField(TEXT("errorCm"), FMath::RoundToDouble(Binding.ErrorCm * 100.0) / 100.0);
			Row->SetNumberField(TEXT("errorDeg"), FMath::RoundToDouble(Binding.ErrorDeg * 100.0) / 100.0);
		}
		Rows.Add(MakeShared<FJsonValueObject>(Row));
	}
	for (const TPair<FString, TSet<FString>>& Pair : DrivenBy)
	{
		if (Pair.Value.Num() > 1)
		{
			Add(TEXT("double_driven"), FString::Printf(TEXT("%s by %s"), *Pair.Key, *FString::Join(Pair.Value.Array(), TEXT(" and "))));
		}
	}
	for (const FString& Name : PresetSubjects)
	{
		if (!ByName.Contains(Name))
		{
			Add(TEXT("missing_preset_subject"), Name);
		}
	}
	for (const FSubject& Subject : Subjects)
	{
		if (!Bound.Contains(Subject.Name))
		{
			Add(TEXT("unbound_subject"), FString::Printf(TEXT("%s (%s)"), *Subject.Name, *Subject.Role));
		}
	}

	TArray<TSharedPtr<FJsonValue>> Problems, Notes;
	const auto Report = [&At](TArray<TSharedPtr<FJsonValue>>& Into, const TCHAR* Check, const FString& Text)
	{
		const TArray<FString>* Places = At.Find(Check);
		Finding(Into, Check, Places ? Places->Num() : 0, Text, Places ? *Places : TArray<FString>());
	};
	Report(Problems, TEXT("unknown_subject"), TEXT("Bindings naming a subject the Live Link client does not have: nothing drives them."));
	Report(Problems, TEXT("role_unsupported"), TEXT("Bindings reading a subject in a role it cannot be read in."));
	Report(Problems, TEXT("disabled_subject"), TEXT("Bindings to a subject that is switched off."));
	Report(Problems, TEXT("dead_source"), TEXT("Bindings to a subject whose source is no longer valid (the device or connection is gone)."));
	Report(Problems, TEXT("no_data"), TEXT("Bindings to a subject that has no frame yet: its source sends nothing."));
	Report(Problems, TEXT("no_controller"), TEXT("Live Link components with no controller for their role: the frames go nowhere."));
	Report(Problems, TEXT("no_target"), TEXT("Controllers whose driven component is missing or not of the kind they drive."));
	Report(Problems, TEXT("double_driven"), TEXT("Components driven by more than one Live Link component: the last to tick wins."));
	Report(Problems, TEXT("not_following"), TEXT("Driven components not where the subject's latest frame puts them (with the controller's offset)."));
	Report(Problems, TEXT("missing_preset_subject"), TEXT("Subjects of the preset the client does not have now."));
	Finding(Notes, TEXT("no_subjects"), Subjects.IsEmpty() ? 1 : 0, TEXT("The Live Link client has no subjects: no source is connected."));
	Report(Notes, TEXT("unbound_subject"), TEXT("Subjects nothing in the level is bound to."));
	Report(Notes, TEXT("not_evaluating"), TEXT("Live Link components with evaluation switched off."));
	Report(Notes, TEXT("editor_update_off"), TEXT("Live Link components that update only in Play, so they were not checked for following."));

	const TSharedPtr<FJsonObject> Out = MakeShared<FJsonObject>();
	Out->SetStringField(TEXT("verdict"), Problems.IsEmpty() ? TEXT("ok") : TEXT("problems"));
	Out->SetArrayField(TEXT("problems"), Problems);
	Out->SetArrayField(TEXT("notes"), Notes);
	Out->SetNumberField(TEXT("subjects"), Subjects.Num());
	Out->SetNumberField(TEXT("bindings"), Bindings.Num());
	TArray<TSharedPtr<FJsonValue>> SubjectRows;
	for (const FSubject& Subject : Subjects)
	{
		const TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("name"), Subject.Name);
		Row->SetStringField(TEXT("role"), Subject.Role);
		Row->SetStringField(TEXT("source"), Subject.Source);
		Row->SetBoolField(TEXT("enabled"), Subject.bEnabled);
		Row->SetBoolField(TEXT("hasData"), Subject.bHasData);
		SubjectRows.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out->SetArrayField(TEXT("subjectRows"), SubjectRows);
	Out->SetArrayField(TEXT("rows"), Rows);
	return Out;
}
} // namespace McpLiveLink
