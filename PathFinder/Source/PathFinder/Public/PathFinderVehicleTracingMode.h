#pragma once

#include "CoreMinimal.h"

namespace PathFinder::RouteOverlay
{
	enum class EPathFinderVehicleTracingMode : uint8
	{
		Off,
		TrafficLoad,
		NetworkUsage,
		NetworkTraffic
	};
}
