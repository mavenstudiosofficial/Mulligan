// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProjectSneak.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"

class FProjectSneakModule : public FDefaultGameModuleImpl
{
	virtual void StartupModule() override
	{
#if DO_CHECK && !WITH_EDITOR
		// Unreal 5.5 can stop the game when a material's background shader preparation finishes late
		// (FMaterialPSORequestManager::MarkCompilationComplete). Shipping has no such check and keeps the feature.
		if (IConsoleVariable* Precaching = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PSOPrecaching")))
		{
			Precaching->Set(0, ECVF_SetByProjectSetting);
		}
#endif
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE( FProjectSneakModule, ProjectSneak, "ProjectSneak" );
 