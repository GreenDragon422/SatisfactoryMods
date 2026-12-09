#include "PathFinderRootGameInstanceModule.h"

#include "PathFinderRouteMapSubsystem.h"
#include "Engine/GameInstance.h"

UPathFinderRootGameInstanceModule::UPathFinderRootGameInstanceModule()
{
	bRootModule = true;
}

void UPathFinderRootGameInstanceModule::DispatchLifecycleEvent(const ELifecyclePhase Phase)
{
	Super::DispatchLifecycleEvent(Phase);

	if (Phase != ELifecyclePhase::INITIALIZATION)
	{
		return;
	}

	UGameInstance* GameInstance = GetGameInstance();
}
