#include "PathFinderRouteMapTileIndex.h"

using namespace PathFinder::RouteMap;

FPathFinderRouteMapTileIndex::FPathFinderRouteMapTileIndex(
	const int32 InTextureSize,
	const int32 InTileSize,
	const float InPaddingPixels)
	: TextureSize(InTextureSize)
	, TileSize(InTileSize)
	, TileCountPerAxis(FMath::DivideAndRoundUp(InTextureSize, InTileSize))
	, PaddingPixels(InPaddingPixels)
{
}

void FPathFinderRouteMapTileIndex::Reset()
{
	TileIndicesBySegmentKey.Empty();
	SegmentKeysByTileIndex.Empty();
	PendingDirtyTileIndices.Empty();
}

void FPathFinderRouteMapTileIndex::DiscardDirtyTilesExceptOccupied()
{
	PendingDirtyTileIndices.Empty();
	MarkAllOccupiedTilesDirty();
}

void FPathFinderRouteMapTileIndex::UpdateSegment(const FString& SegmentKey, const TArray<TArray<FVector2D>>& ProjectedPolylines)
{
	RemoveSegment(SegmentKey);
	const TSet<int32> NewTileIndices = CalculateTileIndices(ProjectedPolylines);
	if (NewTileIndices.IsEmpty())
	{
		return;
	}

	TileIndicesBySegmentKey.Add(SegmentKey, NewTileIndices);
	for (const int32 TileIndex : NewTileIndices)
	{
		SegmentKeysByTileIndex.AddUnique(TileIndex, SegmentKey);
	}
	MarkTilesDirty(NewTileIndices);
}

void FPathFinderRouteMapTileIndex::RemoveSegment(const FString& SegmentKey)
{
	const TSet<int32>* ExistingTileIndices = TileIndicesBySegmentKey.Find(SegmentKey);
	if (ExistingTileIndices == nullptr)
	{
		return;
	}

	const TSet<int32> RemovedTileIndices = *ExistingTileIndices;
	for (const int32 TileIndex : RemovedTileIndices)
	{
		SegmentKeysByTileIndex.RemoveSingle(TileIndex, SegmentKey);
	}
	TileIndicesBySegmentKey.Remove(SegmentKey);
	MarkTilesDirty(RemovedTileIndices);
}

void FPathFinderRouteMapTileIndex::MarkSegmentDirty(const FString& SegmentKey)
{
	const TSet<int32>* TileIndices = TileIndicesBySegmentKey.Find(SegmentKey);
	if (TileIndices != nullptr)
	{
		MarkTilesDirty(*TileIndices);
	}
}

void FPathFinderRouteMapTileIndex::MarkAllOccupiedTilesDirty()
{
	for (const TPair<int32, FString>& SegmentEntry : SegmentKeysByTileIndex)
	{
		PendingDirtyTileIndices.Add(SegmentEntry.Key);
	}
}

void FPathFinderRouteMapTileIndex::MarkTileDirty(const int32 TileIndex)
{
	if (TileIndex >= 0 && TileIndex < TileCountPerAxis * TileCountPerAxis)
	{
		PendingDirtyTileIndices.Add(TileIndex);
	}
}

bool FPathFinderRouteMapTileIndex::ConsumeOneDirtyTile(int32& TileIndex)
{
	if (PendingDirtyTileIndices.IsEmpty())
	{
		return false;
	}

	TSet<int32>::TIterator Iterator = PendingDirtyTileIndices.CreateIterator();
	TileIndex = *Iterator;
	Iterator.RemoveCurrent();
	return true;
}

int32 FPathFinderRouteMapTileIndex::GetPendingDirtyTileCount() const
{
	return PendingDirtyTileIndices.Num();
}

int32 FPathFinderRouteMapTileIndex::GetTileCount() const
{
	return TileCountPerAxis * TileCountPerAxis;
}

int32 FPathFinderRouteMapTileIndex::GetTileCountPerAxis() const
{
	return TileCountPerAxis;
}

FIntRect FPathFinderRouteMapTileIndex::GetTileRect(const int32 TileIndex) const
{
	const int32 TileX = TileIndex % TileCountPerAxis;
	const int32 TileY = TileIndex / TileCountPerAxis;
	const FIntPoint Minimum(TileX * TileSize, TileY * TileSize);
	const FIntPoint Maximum(
		FMath::Min(Minimum.X + TileSize, TextureSize),
		FMath::Min(Minimum.Y + TileSize, TextureSize));
	return FIntRect(Minimum, Maximum);
}

void FPathFinderRouteMapTileIndex::GetSegmentKeysForTile(const int32 TileIndex, TArray<FString>& SegmentKeys) const
{
	SegmentKeys.Reset();
	SegmentKeysByTileIndex.MultiFind(TileIndex, SegmentKeys);
}

TSet<int32> FPathFinderRouteMapTileIndex::CalculateTileIndices(const TArray<TArray<FVector2D>>& ProjectedPolylines) const
{
	TSet<int32> TileIndices;
	for (const TArray<FVector2D>& ProjectedPoints : ProjectedPolylines)
	{
		for (int32 PointIndex = 1; PointIndex < ProjectedPoints.Num(); ++PointIndex)
		{
			FBox2D ProjectedSegmentBounds(ForceInit);
			ProjectedSegmentBounds += ProjectedPoints[PointIndex - 1];
			ProjectedSegmentBounds += ProjectedPoints[PointIndex];
			ProjectedSegmentBounds.Min -= FVector2D(PaddingPixels);
			ProjectedSegmentBounds.Max += FVector2D(PaddingPixels);
			if (ProjectedSegmentBounds.Max.X < 0.0 || ProjectedSegmentBounds.Max.Y < 0.0 ||
				ProjectedSegmentBounds.Min.X >= TextureSize || ProjectedSegmentBounds.Min.Y >= TextureSize)
			{
				continue;
			}

			const int32 MinimumTileX = FMath::Clamp(FMath::FloorToInt(ProjectedSegmentBounds.Min.X / TileSize), 0, TileCountPerAxis - 1);
			const int32 MinimumTileY = FMath::Clamp(FMath::FloorToInt(ProjectedSegmentBounds.Min.Y / TileSize), 0, TileCountPerAxis - 1);
			const int32 MaximumTileX = FMath::Clamp(FMath::FloorToInt(ProjectedSegmentBounds.Max.X / TileSize), 0, TileCountPerAxis - 1);
			const int32 MaximumTileY = FMath::Clamp(FMath::FloorToInt(ProjectedSegmentBounds.Max.Y / TileSize), 0, TileCountPerAxis - 1);

			for (int32 TileY = MinimumTileY; TileY <= MaximumTileY; ++TileY)
			{
				for (int32 TileX = MinimumTileX; TileX <= MaximumTileX; ++TileX)
				{
					TileIndices.Add(TileY * TileCountPerAxis + TileX);
				}
			}
		}
	}
	return TileIndices;
}

void FPathFinderRouteMapTileIndex::MarkTilesDirty(const TSet<int32>& TileIndices)
{
	PendingDirtyTileIndices.Append(TileIndices);
}
