#include "PathFinderRouteMaintenanceTargetingComponent.h"

#include "PathFinderControlTool.h"

namespace PathFinder::RouteMaintenanceTargeting
{
	constexpr float RefreshIntervalSeconds = 0.1f;
}

UPathFinderRouteMaintenanceTargetingComponent::UPathFinderRouteMaintenanceTargetingComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UPathFinderRouteMaintenanceTargetingComponent::BeginTargeting()
{
	bTargetingActive = true;
	RefreshElapsedSeconds = PathFinder::RouteMaintenanceTargeting::RefreshIntervalSeconds;
	SetComponentTickEnabled(true);
}

void UPathFinderRouteMaintenanceTargetingComponent::EndTargeting()
{
	bTargetingActive = false;
	RefreshElapsedSeconds = 0.0f;
	SetComponentTickEnabled(false);
}

void UPathFinderRouteMaintenanceTargetingComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	EndTargeting();
	Super::EndPlay(EndPlayReason);
}

void UPathFinderRouteMaintenanceTargetingComponent::TickComponent(
	const float DeltaTime,
	const ELevelTick TickType,
	FActorComponentTickFunction* const ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!bTargetingActive)
	{
		return;
	}

	APathFinderControlTool* const ControlTool = Cast<APathFinderControlTool>(GetOwner());
	if (ControlTool == nullptr)
	{
		EndTargeting();
		return;
	}
	if (!ControlTool->IsRouteMaintenanceTargetingAllowed())
	{
		ControlTool->StopRouteMaintenanceTargeting();
		return;
	}

	RefreshElapsedSeconds += FMath::Max(DeltaTime, 0.0f);
	if (RefreshElapsedSeconds >= PathFinder::RouteMaintenanceTargeting::RefreshIntervalSeconds)
	{
		RefreshElapsedSeconds = 0.0f;
		ControlTool->RefreshRouteMaintenanceTargeting();
	}
}
