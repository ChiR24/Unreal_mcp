// An engine helper that warns before it goes on ("This could break connections...") asks through a suppressable
// dialog. Every request runs unattended, where the editor cancels that window, and the helper then returns having
// changed nothing: a variable any node read kept its type behind "Score is now Float", and one with a RepNotify
// function kept its name behind "Variable renamed successfully". The caller of the tool has said what it wants, so
// for the life of this object the warning counts as one the user has turned off, which is how the engine itself goes
// on without asking. The user's own setting is put back after.

#pragma once

#include "CoreMinimal.h"
#include "Misc/ConfigCacheIni.h"

struct FMcpEngineWarningAccepted
{
    /** InKey: the ini name the engine gives the dialog (FSuppressableWarningDialog::FSetupInfo), the same in every 5.x. */
    explicit FMcpEngineWarningAccepted(const TCHAR* InKey)
        : Key(InKey)
    {
        bHadSetting = GConfig->GetBool(Section, Key, bWasSuppressed, GEditorPerProjectIni);
        GConfig->SetBool(Section, Key, true, GEditorPerProjectIni);
    }
    ~FMcpEngineWarningAccepted()
    {
        if (bHadSetting)
        {
            GConfig->SetBool(Section, Key, bWasSuppressed, GEditorPerProjectIni);
        }
        else
        {
            GConfig->RemoveKey(Section, Key, GEditorPerProjectIni);
        }
    }
    FMcpEngineWarningAccepted(const FMcpEngineWarningAccepted&) = delete;
    FMcpEngineWarningAccepted& operator=(const FMcpEngineWarningAccepted&) = delete;

private:
    static constexpr const TCHAR* Section = TEXT("SuppressableDialogs");
    const TCHAR* Key;
    bool bHadSetting = false;
    bool bWasSuppressed = false;
};
