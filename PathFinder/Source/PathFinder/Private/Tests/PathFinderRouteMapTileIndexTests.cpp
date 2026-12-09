#if WITH_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "PathFinderRouteMapTileIndex.h"

using namespace PathFinder::RouteMap;

namespace PathFinder::Tests::RouteMapTileIndex
{
	TSet<int32> ConsumeAllDirtyTiles(FPathFinderRouteMapTileIndex& TileIndex)
	{
		TSet<int32> DirtyTiles;
		int32 DirtyTileIndex = INDEX_NONE;
		while (TileIndex.ConsumeOneDirtyTile(DirtyTileIndex))
		{
			DirtyTiles.Add(DirtyTileIndex);
		}
		return DirtyTiles;
	}
}

using namespace PathFinder::Tests::RouteMapTileIndex;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMapTileIndexTargetsChangedSegmentTest,
	"PathFinder.RouteMap.TileIndexTargetsChangedSegment",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMapTileIndexTargetsChangedSegmentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FPathFinderRouteMapTileIndex TileIndex(1024, 256, 4.0f);
	TileIndex.UpdateSegment(TEXT("segment"), {{FVector2D(20.0f, 20.0f), FVector2D(100.0f, 100.0f)}});
	TSet<int32> DirtyTiles = ConsumeAllDirtyTiles(TileIndex);
	TestEqual(TEXT("Adding one segment dirties one tile"), DirtyTiles.Num(), 1);
	TestTrue(TEXT("Adding one segment dirties its tile"), DirtyTiles.Contains(0));

	TileIndex.UpdateSegment(TEXT("segment"), {{FVector2D(700.0f, 700.0f), FVector2D(760.0f, 760.0f)}});
	DirtyTiles = ConsumeAllDirtyTiles(TileIndex);
	TestEqual(TEXT("Changing one segment dirties two tiles"), DirtyTiles.Num(), 2);
	TestTrue(TEXT("Changing one segment dirties its old tile"), DirtyTiles.Contains(0));
	TestTrue(TEXT("Changing one segment dirties its new tile"), DirtyTiles.Contains(10));

	TileIndex.RemoveSegment(TEXT("segment"));
	DirtyTiles = ConsumeAllDirtyTiles(TileIndex);
	TestEqual(TEXT("Removing one segment dirties one tile"), DirtyTiles.Num(), 1);
	TestTrue(TEXT("Removing one segment dirties its old tile"), DirtyTiles.Contains(10));

	TileIndex.UpdateSegment(
		TEXT("separate polylines"),
		{
			{FVector2D(20.0f, 20.0f), FVector2D(100.0f, 100.0f)},
			{FVector2D(900.0f, 900.0f), FVector2D(980.0f, 980.0f)}
		});
	DirtyTiles = ConsumeAllDirtyTiles(TileIndex);
	TestEqual(TEXT("Separate polylines do not create a connecting dirty region"), DirtyTiles.Num(), 2);
	TestTrue(TEXT("The first polyline dirties its tile"), DirtyTiles.Contains(0));
	TestTrue(TEXT("The second polyline dirties its tile"), DirtyTiles.Contains(15));

	TileIndex.DiscardDirtyTilesExceptOccupied();
	DirtyTiles = ConsumeAllDirtyTiles(TileIndex);
	TestEqual(TEXT("A new render target dirties only occupied tiles"), DirtyTiles.Num(), 2);
	TestTrue(TEXT("The new target includes the first occupied tile"), DirtyTiles.Contains(0));
	TestTrue(TEXT("The new target includes the second occupied tile"), DirtyTiles.Contains(15));
	return true;
}

#endif
