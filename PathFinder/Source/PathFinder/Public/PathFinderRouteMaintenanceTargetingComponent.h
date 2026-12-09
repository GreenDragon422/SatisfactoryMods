#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PathFinderRouteMaintenanceTargetingComponent.generated.h"

/**
 * Owns the local route-maintenance acquisition lifecycle.  The control tool
 * remains the mode and RPC owner; this component never shares its tick gate
 * with station replacement work.
 */
UCLASS(ClassGroup = (PathFinder), meta = (BlueprintSpawnableComponent))
class PATHFINDER_API UPathFinderRouteMaintenanceTargetingComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPathFinderRouteMaintenanceTargetingComponent();

	void BeginTargeting();
	void EndTargeting();
	bool IsTargetingActive() const { return bTargetingActive; }

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	bool bTargetingActive{false};
	float RefreshElapsedSeconds{0.0f};
};
