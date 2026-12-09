#pragma once

#include "CoreMinimal.h"

namespace PathFinder::RouteMap
{

class FPathFinderRouteMapProjection
{
public:
	static constexpr int32 TextureSize = 8192;
	static FVector2D ProjectWorldPoint(const FVector& WorldPoint);
};
}
