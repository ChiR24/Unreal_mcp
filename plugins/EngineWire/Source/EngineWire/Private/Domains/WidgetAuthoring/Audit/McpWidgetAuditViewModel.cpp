// Copyright (c) 2025 EngineWire Contributors
//
// audit_widget's viewmodel check (T003, McpWidgetAudit.h): each MVVM binding of the Widget Blueprint walked from its
// head (Self, a widget of the tree, or a viewmodel of the view) field by field, as McpWidgetViewModel writes paths, and
// what each end holds exported as facts for rule set widget (Resources/Rules/widget.dl), which judges them. Findings: a path whose head or a field is gone (it fails to compile), source and destination of types that do not
// convert with no conversion function, a one-way or two-way binding from a class that sends no field notifications (it
// copies once and never again), and, as notes, disabled bindings and viewmodels no binding reads.

#include "Domains/WidgetAuthoring/Audit/McpWidgetAudit.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Widget.h"
#include "Domains/WidgetAuthoring/ViewModel/McpWidgetViewModel.h"
#include "Engine/MemberReference.h"
#include "Foundation/Datalog/McpRuleSets.h"
#include "UObject/UnrealType.h"
#include "WidgetBlueprint.h"

namespace McpWidgetAudit
{
namespace
{
struct FEnd
{
    const FProperty* Property = nullptr; // the last field's value (a getter's return, a setter's first parameter)
    const UStruct* Head = nullptr;
    FGuid Context;
    FString Missing;
};

FEnd Walk(UWidgetBlueprint& Widget, UObject* View, const UScriptStruct* PathStruct, void* Path, bool bDestination)
{
    using namespace McpWidgetViewModel;
    FEnd End;
    const FString Source = ReadEnum(PathStruct, Path, TEXT("Source"));
    const FName WidgetName = ReadName(PathStruct, Path, TEXT("WidgetName"));
    End.Context = ReadGuid(PathStruct, Path, TEXT("ContextId"));
    if (Source == TEXT("SelfContext") || (Source.IsEmpty() && WidgetName.IsNone() && !End.Context.IsValid()))
    {
        End.Head = Widget.SkeletonGeneratedClass;
    }
    else if (!WidgetName.IsNone() && Source != TEXT("ViewModel"))
    {
        const UWidget* Child = Widget.WidgetTree ? Widget.WidgetTree->FindWidget(WidgetName) : nullptr;
        End.Head = Child ? Child->GetClass() : nullptr;
        End.Missing = Child ? FString() : FString::Printf(TEXT("widget %s"), *WidgetName.ToString());
    }
    else
    {
        const FViewArray Models = ViewArray(View, TEXT("AvailableViewModels"));
        for (int32 Index = 0; Index < Models.Num() && !End.Head; ++Index)
        {
            if (ReadGuid(Models.Struct, Models.At(Index), TEXT("ViewModelContextId")) == End.Context)
            {
                End.Head = Cast<UClass>(ReadObject(Models.Struct, Models.At(Index), TEXT("NotifyFieldValueClass")));
            }
        }
        End.Missing = End.Head ? FString() : TEXT("its viewmodel");
    }
    const FArrayProperty* Paths = CastField<FArrayProperty>(FieldOf(PathStruct, TEXT("Paths")));
    const FStructProperty* Element = Paths ? CastField<FStructProperty>(Paths->Inner) : nullptr;
    if (!End.Head || !Element)
    {
        return End;
    }
    FScriptArrayHelper Fields(Paths, Paths->ContainerPtrToValuePtr<void>(Path));
    const UStruct* Owner = End.Head;
    for (int32 Index = 0; Index < Fields.Num(); ++Index)
    {
        const FMemberReference* Reference = ReferenceOf(Element->Struct, Fields.GetRawPtr(Index));
        const FName Name = Reference ? Reference->GetMemberName() : NAME_None;
        const UStruct* Lookup = Owner ? SkeletonOf(Owner) : nullptr;
        const FProperty* Property = Lookup ? FindFProperty<FProperty>(Lookup, Name) : nullptr;
        const UFunction* Function = !Property && Cast<UClass>(Lookup) ? Cast<UClass>(Lookup)->FindFunctionByName(Name) : nullptr;
        if (Function)
        {
            Property = Function->GetReturnProperty();
            for (TFieldIterator<FProperty> Param(Function); bDestination && Param && Param->HasAnyPropertyFlags(CPF_Parm); ++Param)
            {
                if (!Param->HasAnyPropertyFlags(CPF_ReturnParm))
                {
                    Property = *Param;
                    break;
                }
            }
        }
        if (!Property && !Function)
        {
            End.Missing = FString::Printf(TEXT("field %s"), *Name.ToString());
            End.Property = nullptr;
            return End;
        }
        End.Property = Property;
        Owner = NextOwner(Property);
    }
    return End;
}

// A binding as the details name it.
struct FBindingRead
{
    FString Name;
    FEnd Source;
    FEnd Destination;
};

// An end's last field: its type as facts, keyed by binding and end.
void ExportType(McpDatalog::FFactSet& Facts, TSet<const UClass*>& Classes, int32 Binding, int32 End, const FProperty* Property)
{
    using McpDatalog::FValue;
    if (!Property)
    {
        return;
    }
    const FString Key = FString::Printf(TEXT("%d.%d"), Binding, End);
    Facts.Add(TEXT("end_type"), {FValue::Number(Binding), FValue::Number(End), FValue::Symbol(Key)});
    if (Property->IsA<FNumericProperty>())
    {
        Facts.Add(TEXT("numeric"), {FValue::Symbol(Key)});
    }
    if (Property->IsA<FByteProperty>())
    {
        Facts.Add(TEXT("byte"), {FValue::Symbol(Key)});
    }
    const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property);
    if (Object && Object->PropertyClass)
    {
        Facts.Add(TEXT("object_of"), {FValue::Symbol(Key), FValue::Symbol(Object->PropertyClass->GetPathName())});
        Classes.Add(Object->PropertyClass);
    }
}

void Add(TArray<FFinding>& Out, const FString& Kind, int32 Severity, const FString& Binding, const FString& Detail)
{
    FFinding& Finding = Out.AddDefaulted_GetRef();
    Finding.Kind = Kind;
    Finding.Severity = Severity;
    Finding.Widget = Binding;
    Finding.Detail = Detail;
}
} // namespace

bool CheckViewModels(UWidgetBlueprint& Widget, TArray<FFinding>& Out, FString* OutError)
{
    using McpDatalog::FValue;
    using namespace McpWidgetViewModel;
    UObject* View = McpWidgetViewModel::View(&Widget, false);
    if (!View)
    {
        return false;
    }
    const FViewArray Bindings = ViewArray(View, TEXT("Bindings"));
    const FStructProperty* PathField = Bindings.Struct ? CastField<FStructProperty>(FieldOf(Bindings.Struct, TEXT("SourcePath"))) : nullptr;
    McpDatalog::FFactSet Facts;
    TArray<FBindingRead> Read;
    TSet<const UClass*> Classes;
    for (int32 Index = 0; PathField && Index < Bindings.Num(); ++Index)
    {
        uint8* Binding = Bindings.At(Index);
        const TSharedPtr<FJsonObject> Row = BindingRow(View, Bindings, Index);
        FBindingRead& Bound = Read.AddDefaulted_GetRef();
        Bound.Name = Row->GetStringField(TEXT("source")) + TEXT(" -> ") + Row->GetStringField(TEXT("destination"));
        Bound.Source = Walk(Widget, View, PathField->Struct, ValuePtr(Bindings.Struct, Binding, TEXT("SourcePath")), false);
        Bound.Destination = Walk(Widget, View, PathField->Struct, ValuePtr(Bindings.Struct, Binding, TEXT("DestinationPath")), true);
        const FString Mode = Row->GetStringField(TEXT("mode"));
        Facts.Add(TEXT("binding"), {FValue::Number(Index), FValue::Number(Row->GetBoolField(TEXT("enabled")) ? 1 : 0),
                                    FValue::Number(Row->GetBoolField(TEXT("conversion")) ? 1 : 0), FValue::Symbol(Mode)});
        for (const FEnd* End : {&Bound.Source, &Bound.Destination})
        {
            const int32 Which = End == &Bound.Source ? 0 : 1;
            Facts.Add(TEXT("uses"), {FValue::Number(Index), FValue::Symbol(End->Context.ToString())});
            if (!End->Missing.IsEmpty())
            {
                Facts.Add(TEXT("gone"), {FValue::Number(Index), FValue::Number(Which)});
            }
            ExportType(Facts, Classes, Index, Which, End->Property);
        }
        // The value flows from the destination for a to_source binding.
        const FProperty* From = Mode == TEXT("to_source") ? Bound.Destination.Property : Bound.Source.Property;
        const FProperty* To = Mode == TEXT("to_source") ? Bound.Source.Property : Bound.Destination.Property;
        if (From && To && From->SameType(To))
        {
            Facts.Add(TEXT("same_type"), {FValue::Number(Index)});
        }
        if (const UClass* Head = Cast<UClass>(Bound.Source.Head))
        {
            Facts.Add(TEXT("head"), {FValue::Number(Index), FValue::Symbol(Head->GetPathName())});
            if (Notifies(Head))
            {
                Facts.Add(TEXT("notifies"), {FValue::Symbol(Head->GetPathName())});
            }
        }
    }
    for (const UClass* Class : Classes)
    {
        for (const UStruct* Super = Class; Super; Super = Super->GetSuperStruct())
        {
            Facts.Add(TEXT("is_a"), {FValue::Symbol(Class->GetPathName()), FValue::Symbol(Super->GetPathName())});
        }
    }
    const FViewArray Models = ViewArray(View, TEXT("AvailableViewModels"));
    for (int32 Index = 0; Index < Models.Num(); ++Index)
    {
        Facts.Add(TEXT("model"), {FValue::Number(Index), FValue::Symbol(ReadGuid(Models.Struct, Models.At(Index), TEXT("ViewModelContextId")).ToString())});
    }
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("widget"), Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return true;
    }
    for (const TArray<FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        const int32 Index = int32(Row[1].Int);
        const FString& Kind = Row[3].Text;
        const int32 Severity = int32(Row[4].Int);
        if (Row[0].Int == 5)
        {
            Add(Out, Kind, Severity, ReadName(Models.Struct, Models.At(Index), TEXT("ViewModelName")).ToString(), TEXT("no binding reads or writes this viewmodel"));
            continue;
        }
        const FBindingRead& Bound = Read[Index];
        if (Kind == TEXT("mvvm_disabled_binding"))
        {
            Add(Out, Kind, Severity, Bound.Name, TEXT("the binding is disabled"));
        }
        else if (Kind == TEXT("mvvm_broken_path"))
        {
            const bool bSource = !Bound.Source.Missing.IsEmpty();
            Add(Out, Kind, Severity, Bound.Name, FString::Printf(TEXT("the %s path's %s is gone: the Widget Blueprint fails to compile"),
                bSource ? TEXT("source") : TEXT("destination"), bSource ? *Bound.Source.Missing : *Bound.Destination.Missing));
        }
        else if (Kind == TEXT("mvvm_type_mismatch"))
        {
            Add(Out, Kind, Severity, Bound.Name, FString::Printf(TEXT("%s does not convert to %s and the binding has no conversion function"),
                *Bound.Source.Property->GetCPPType(), *Bound.Destination.Property->GetCPPType()));
        }
        else
        {
            Add(Out, Kind, Severity, Bound.Name, FString::Printf(TEXT("%s sends no field notifications, so the binding copies the value once and never again"),
                *Cast<UClass>(Bound.Source.Head)->GetName()));
        }
    }
    return true;
}
} // namespace McpWidgetAudit
