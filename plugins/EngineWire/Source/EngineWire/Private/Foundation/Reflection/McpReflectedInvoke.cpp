#include "Foundation/Reflection/McpReflectedInvoke.h"

#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "JsonObjectConverter.h"
#include "UObject/Class.h"
#include "UObject/Script.h"
#include "UObject/UnrealType.h"

namespace {
// What a caller supplies: a return value or a pure out parameter is produced by the call.
TArray<FProperty *> SuppliedParams(const UFunction *Function) {
  TArray<FProperty *> Params;
  for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    if (!It->HasAnyPropertyFlags(CPF_ReturnParm) && (!It->HasAnyPropertyFlags(CPF_OutParm) || It->HasAnyPropertyFlags(CPF_ReferenceParm))) {
      Params.Add(*It);
    }
  }
  return Params;
}

// "StartStage takes Stage (int32)", or that it takes none.
FString TakesText(const UFunction *Function) {
  const FString Names = FString::JoinBy(SuppliedParams(Function), TEXT(", "), [](const FProperty *Each) {
    return FString::Printf(TEXT("%s (%s)"), *Each->GetName(), *Each->GetCPPType());
  });
  return FString::Printf(TEXT("%s takes %s"), *Function->GetName(), Names.IsEmpty() ? TEXT("no arguments") : *Names);
}
} // namespace

bool McpReadCallArguments(const TSharedPtr<FJsonObject> &Payload, const UFunction *Function,
                          TSharedPtr<FJsonObject> &OutArgs, FString &OutError) {
  const TSharedPtr<FJsonValue> Given = Payload->TryGetField(TEXT("arguments"));
  const TSharedPtr<FJsonObject> *Named = nullptr;
  const TArray<TSharedPtr<FJsonValue>> *Listed = nullptr;
  if (!Given.IsValid() || Given->IsNull()) {
    return true;
  }
  if (Given->TryGetObject(Named)) {
    OutArgs = *Named;
    return true;
  }
  const TArray<FProperty *> Params = SuppliedParams(Function);
  if (!Given->TryGetArray(Listed) || Listed->Num() > Params.Num()) {
    OutError = FString::Printf(TEXT("%s; arguments is an object by those names, or a list in that order. Nothing was called."), *TakesText(Function));
    return false;
  }
  OutArgs = MakeShared<FJsonObject>();
  for (int32 At = 0; At < Listed->Num(); ++At) {
    OutArgs->SetField(Params[At]->GetName(), (*Listed)[At]);
  }
  return true;
}

FMcpScopedParamBlock::FMcpScopedParamBlock(UFunction *InFunction)
    : Function(InFunction),
      Memory(static_cast<uint8 *>(
          FMemory::Malloc(FMath::Max<int32>(InFunction->ParmsSize, 1), 16))) {
  FMemory::Memzero(Memory, FMath::Max<int32>(Function->ParmsSize, 1));
  for (TFieldIterator<FProperty> It(Function);
       It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    It->InitializeValue_InContainer(Memory);
  }
}

FMcpScopedParamBlock::~FMcpScopedParamBlock() {
  for (TFieldIterator<FProperty> It(Function);
       It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    It->DestroyValue_InContainer(Memory);
  }
  FMemory::Free(Memory);
}

bool McpBindJsonArgsToParams(UFunction *Function,
                             const TSharedPtr<FJsonObject> &Args,
                             uint8 *ParamBlock,
                             TArray<TSharedPtr<FJsonValue>> &OutUnset,
                             FString &OutError) {
  if (Function == nullptr || ParamBlock == nullptr) {
    OutError = TEXT("No function or parameter block to bind.");
    return false;
  }

  int32 Found = 0;
  for (FProperty *Property : SuppliedParams(Function)) {
    const TSharedPtr<FJsonValue> Value =
        Args.IsValid() ? Args->TryGetField(Property->GetName()) : nullptr;
    if (!Value.IsValid()) {
      OutUnset.Add(MakeShared<FJsonValueString>(Property->GetName()));
      continue;
    }
    ++Found;
    if (!FJsonObjectConverter::JsonValueToUProperty(
            Value, Property, Property->ContainerPtrToValuePtr<void>(ParamBlock),
            0, 0)) {
      OutError = FString::Printf(TEXT("Could not convert argument '%s' to %s."),
                                 *Property->GetName(), *Property->GetCPPType());
      return false;
    }
  }
  // A name the function does not have was dropped, and the call ran on the zero value in its place and answered success:
  // {"N": 2} for a parameter Stage opened stage 0.
  if (Args.IsValid() && Found < Args->Values.Num()) {
    TArray<FString> Given;
    for (const auto &Each : Args->Values) {
      Given.Add(McpJsonKey(Each.Key));
    }
    OutError = FString::Printf(TEXT("%s; it was given %s. Nothing was called."), *TakesText(Function), *FString::Join(Given, TEXT(", ")));
    return false;
  }
  return true;
}

FString McpConsoleFunctionRefusal(const UFunction *Function) {
  return Function && Function->HasAnyFunctionFlags(FUNC_Exec)
             ? FString::Printf(TEXT("%s is a console command: run it with system_control console_command, where the ")
                               TEXT("console's rules apply. Nothing was called."), *Function->GetName())
             : FString();
}

bool McpInvokeWithArgs(UObject *Target, UFunction *Function, const TSharedPtr<FJsonObject> &Args,
                       TSharedPtr<FJsonObject> &OutOutputs, TArray<TSharedPtr<FJsonValue>> &OutUnset, FString &OutError) {
  if (Target == nullptr || Function == nullptr) {
    OutError = TEXT("No object or function to call.");
    return false;
  }
  OutError = McpConsoleFunctionRefusal(Function);
  if (!OutError.IsEmpty()) {
    return false;
  }
  FEditorScriptExecutionGuard ScriptGuard;
  // The parameter block is constructed, bound and destroyed through the function's own property chain: a merely
  // zeroed buffer discarded every argument while still reporting success, so a bool argument always arrived false.
  FMcpScopedParamBlock Params(Function);
  if (!McpBindJsonArgsToParams(Function, Args, Params.Data(), OutUnset, OutError)) {
    return false;
  }
  Target->ProcessEvent(Function, Params.Data());
  OutOutputs = McpReadParamOutputs(Function, Params.Data());
  return true;
}

TSharedPtr<FJsonObject> McpReadParamOutputs(UFunction *Function,
                                            const uint8 *ParamBlock) {
  TSharedPtr<FJsonObject> Outputs = MakeShared<FJsonObject>();
  if (Function == nullptr || ParamBlock == nullptr) {
    return Outputs;
  }

  for (TFieldIterator<FProperty> It(Function);
       It && It->HasAnyPropertyFlags(CPF_Parm); ++It) {
    FProperty *Property = *It;
    if (!Property->HasAnyPropertyFlags(CPF_OutParm | CPF_ReturnParm)) {
      continue;
    }
    const TSharedPtr<FJsonValue> Value =
        FJsonObjectConverter::UPropertyToJsonValue(
            Property,
            Property->ContainerPtrToValuePtr<void>(
                const_cast<uint8 *>(ParamBlock)),
            0, 0);
    if (Value.IsValid()) {
      Outputs->SetField(Property->GetName(), Value);
    }
  }
  return Outputs;
}
