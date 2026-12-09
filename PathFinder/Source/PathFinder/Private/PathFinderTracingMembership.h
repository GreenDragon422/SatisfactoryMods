#pragma once

#include "CoreMinimal.h"
#include "PathFinderRouteTypes.h"

class AFGWheeledVehicleIdentifier;

namespace PathFinder::Vehicle
{
class FPathFinderTracingMembership
{
public:
	using FKey = TObjectKey<AFGWheeledVehicleIdentifier>;

	TSet<FString> TakeVehicle(FKey VehicleKey)
	{
		TSet<FString> SegmentKeys;
		if (TSet<FString>* ExistingSegmentKeys = SegmentKeysByVehicle.Find(VehicleKey))
		{
			SegmentKeys = MoveTemp(*ExistingSegmentKeys);
			SegmentKeysByVehicle.Remove(VehicleKey);
		}
		return SegmentKeys;
	}

	void PutVehicle(FKey VehicleKey, TSet<FString>&& SegmentKeys)
	{
		SegmentKeysByVehicle.Add(VehicleKey, MoveTemp(SegmentKeys));
	}

	void AddEdge(const FString& SegmentKey, const FGuid& FromNodeGuid, const FGuid& ToNodeGuid)
	{
		int32& ReferenceCount = RouteSegmentReferenceCounts.FindOrAdd(SegmentKey);
		if (ReferenceCount++ == 0)
		{
			const int32 SegmentKeyIndex = RouteSegmentKeys.Add(SegmentKey);
			RouteSegmentKeyIndexes.Add(SegmentKey, SegmentKeyIndex);

			PathFinder::Routing::FPathFinderPaintSample& PaintSample = PaintSamplesBySegmentKey.Add(SegmentKey);
			PaintSample.FromNodeGuid = FromNodeGuid;
			PaintSample.ToNodeGuid = ToNodeGuid;
		}
	}

	void ReleaseEdge(const FString& SegmentKey)
	{
		int32* ReferenceCount = RouteSegmentReferenceCounts.Find(SegmentKey);
		if (ReferenceCount == nullptr)
		{
			return;
		}

		if (--(*ReferenceCount) > 0)
		{
			return;
		}

		RouteSegmentReferenceCounts.Remove(SegmentKey);
		PaintSamplesBySegmentKey.Remove(SegmentKey);

		const int32* SegmentKeyIndex = RouteSegmentKeyIndexes.Find(SegmentKey);
		if (SegmentKeyIndex != nullptr && RouteSegmentKeys.IsValidIndex(*SegmentKeyIndex))
		{
			const int32 RemovedIndex = *SegmentKeyIndex;
			RouteSegmentKeys.RemoveAtSwap(RemovedIndex, 1, EAllowShrinking::No);
			if (RouteSegmentKeys.IsValidIndex(RemovedIndex))
			{
				RouteSegmentKeyIndexes.FindOrAdd(RouteSegmentKeys[RemovedIndex]) = RemovedIndex;
			}
		}
		RouteSegmentKeyIndexes.Remove(SegmentKey);
	}

	const TMap<FString, int32>& GetRouteSegmentReferenceCounts() const
	{
		return RouteSegmentReferenceCounts;
	}

	const TArray<FString>& GetRouteSegmentKeys() const
	{
		return RouteSegmentKeys;
	}

	const TMap<FString, PathFinder::Routing::FPathFinderPaintSample>& GetPaintSamplesBySegmentKey() const
	{
		return PaintSamplesBySegmentKey;
	}

	void Clear()
	{
		SegmentKeysByVehicle.Empty();
		RouteSegmentReferenceCounts.Empty();
		RouteSegmentKeys.Empty();
		RouteSegmentKeyIndexes.Empty();
		PaintSamplesBySegmentKey.Empty();
	}

private:
	TMap<FKey, TSet<FString>> SegmentKeysByVehicle;
	TMap<FString, int32> RouteSegmentReferenceCounts;
	TArray<FString> RouteSegmentKeys;
	TMap<FString, int32> RouteSegmentKeyIndexes;
	TMap<FString, PathFinder::Routing::FPathFinderPaintSample> PaintSamplesBySegmentKey;
};
}
