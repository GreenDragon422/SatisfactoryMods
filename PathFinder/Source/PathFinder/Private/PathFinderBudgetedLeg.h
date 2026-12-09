#pragma once

#include "CoreMinimal.h"

class UFGVehiclePathNetwork;
class UFGVehiclePathPreset;

namespace PathFinder::Routing
{
class FPathFinderBudgetedLeg
{
public:
	FPathFinderBudgetedLeg(UFGVehiclePathNetwork* Network, const UFGVehiclePathPreset* Preset, const FGuid& From, const FGuid& To);
	~FPathFinderBudgetedLeg();
	bool Step(double DeadlineSeconds, TFunctionRef<void(const FGuid&, const FGuid&)> Emit);

private:
	struct FState;
	TUniquePtr<FState> State;
};
}
