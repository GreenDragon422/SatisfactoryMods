#include "PathFinderRouteMapProjection.h"

using namespace PathFinder::RouteMap;

namespace PathFinder::RouteMap::Projection
{
	constexpr double RouteMapProjectionWestBoundCentimeters = -324698.832031;
	constexpr double RouteMapProjectionEastBoundCentimeters = 425301.832031;
	constexpr double RouteMapProjectionNorthBoundCentimeters = -375000.0;
	constexpr double RouteMapProjectionSouthBoundCentimeters = 375000.0;
}

using namespace PathFinder::RouteMap::Projection;

FVector2D FPathFinderRouteMapProjection::ProjectWorldPoint(const FVector& WorldPoint)
{
	const double HorizontalAlpha =
		(WorldPoint.X - RouteMapProjectionWestBoundCentimeters) /
		(RouteMapProjectionEastBoundCentimeters - RouteMapProjectionWestBoundCentimeters);
	const double VerticalAlpha =
		(WorldPoint.Y - RouteMapProjectionNorthBoundCentimeters) /
		(RouteMapProjectionSouthBoundCentimeters - RouteMapProjectionNorthBoundCentimeters);
	return FVector2D(HorizontalAlpha * TextureSize, VerticalAlpha * TextureSize);
}
