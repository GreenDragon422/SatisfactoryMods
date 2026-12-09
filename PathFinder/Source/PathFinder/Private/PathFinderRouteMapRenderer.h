#pragma once

#include "CoreMinimal.h"
#include "PathFinderRouteTypes.h"

class UCanvasRenderTarget2D;

namespace PathFinder::RouteMap
{
	class FPathFinderRouteMapSnapshot;

class FPathFinderRouteMapRenderer
{
public:
	static bool ClearTile(
		UObject* WorldContextObject,
		UCanvasRenderTarget2D* RenderTarget,
		const FIntRect& TileRect,
		const FLinearColor& ClearColor);

	static bool DrawSegment(
		UObject* WorldContextObject,
		UCanvasRenderTarget2D* RenderTarget,
		const FIntRect& TileRect,
		const FString& SegmentKey,
		const FPathFinderRouteMapSnapshot& RouteSnapshot,
		const TSet<FString>& AssignedSegmentKeys,
		const TMultiMap<FString, Routing::FPathFinderPaintSample>& AssignedSamplesBySegmentKey);
};
}
