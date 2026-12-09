#pragma once

#include "CoreMinimal.h"

namespace PathFinder::RouteMap
{

class FPathFinderRouteMapTileIndex
{
public:
	FPathFinderRouteMapTileIndex(int32 InTextureSize, int32 InTileSize, float InPaddingPixels);

	void Reset();
	void DiscardDirtyTilesExceptOccupied();
	void UpdateSegment(const FString& SegmentKey, const TArray<TArray<FVector2D>>& ProjectedPolylines);
	void RemoveSegment(const FString& SegmentKey);
	void MarkSegmentDirty(const FString& SegmentKey);
	void MarkAllOccupiedTilesDirty();
	void MarkTileDirty(int32 TileIndex);
	bool ConsumeOneDirtyTile(int32& TileIndex);
	int32 GetPendingDirtyTileCount() const;
	int32 GetTileCount() const;
	int32 GetTileCountPerAxis() const;
	FIntRect GetTileRect(int32 TileIndex) const;
	void GetSegmentKeysForTile(int32 TileIndex, TArray<FString>& SegmentKeys) const;

private:
	TSet<int32> CalculateTileIndices(const TArray<TArray<FVector2D>>& ProjectedPolylines) const;
	void MarkTilesDirty(const TSet<int32>& TileIndices);

	int32 TextureSize;
	int32 TileSize;
	int32 TileCountPerAxis;
	float PaddingPixels;
	TMap<FString, TSet<int32>> TileIndicesBySegmentKey;
	TMultiMap<int32, FString> SegmentKeysByTileIndex;
	TSet<int32> PendingDirtyTileIndices;
};
}
