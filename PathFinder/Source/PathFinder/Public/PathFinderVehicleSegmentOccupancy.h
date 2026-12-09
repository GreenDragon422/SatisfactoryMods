#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

namespace PathFinder::Vehicle
{

class FPathFinderVehicleSegmentOccupancy
{
public:
	bool UpdateVehicle(UObject* Vehicle, const FString& SegmentKey)
	{
		if (Vehicle == nullptr)
		{
			return false;
		}

		const TObjectKey<UObject> VehicleKey(Vehicle);
		const FString* PreviousSegmentKey = SegmentKeyByVehicle.Find(VehicleKey);
		const bool bHadPreviousSegment = PreviousSegmentKey != nullptr;
		if (PreviousSegmentKey != nullptr && *PreviousSegmentKey == SegmentKey)
		{
			return false;
		}

		if (PreviousSegmentKey != nullptr)
		{
			RemoveVehicleFromSegment(VehicleKey, *PreviousSegmentKey);
			SegmentKeyByVehicle.Remove(VehicleKey);
		}

		if (SegmentKey.IsEmpty())
		{
			return bHadPreviousSegment;
		}

		SegmentKeyByVehicle.Add(VehicleKey, SegmentKey);
		VehiclesBySegmentKey.FindOrAdd(SegmentKey).Add(VehicleKey);
		return true;
	}

	bool RemoveVehicle(UObject* Vehicle)
	{
		if (Vehicle == nullptr)
		{
			return false;
		}

		const TObjectKey<UObject> VehicleKey(Vehicle);
		const FString* SegmentKey = SegmentKeyByVehicle.Find(VehicleKey);
		if (SegmentKey == nullptr)
		{
			return false;
		}

		RemoveVehicleFromSegment(VehicleKey, *SegmentKey);
		SegmentKeyByVehicle.Remove(VehicleKey);
		return true;
	}

	int32 GetVehicleCount(const FString& SegmentKey) const
	{
		const TSet<TObjectKey<UObject>>* Vehicles = VehiclesBySegmentKey.Find(SegmentKey);
		return Vehicles != nullptr ? Vehicles->Num() : 0;
	}

	FString GetVehicleSegment(UObject* Vehicle) const
	{
		if (Vehicle == nullptr)
		{
			return FString();
		}
		const FString* SegmentKey = SegmentKeyByVehicle.Find(TObjectKey<UObject>(Vehicle));
		return SegmentKey != nullptr ? *SegmentKey : FString();
	}

	int32 GetTrackedVehicleCount() const
	{
		return SegmentKeyByVehicle.Num();
	}

	const TMap<FString, TSet<TObjectKey<UObject>>>& GetOccupiedSegments() const
	{
		return VehiclesBySegmentKey;
	}

	void Clear()
	{
		SegmentKeyByVehicle.Empty();
		VehiclesBySegmentKey.Empty();
	}

private:
	void RemoveVehicleFromSegment(const TObjectKey<UObject>& VehicleKey, const FString& SegmentKey)
	{
		TSet<TObjectKey<UObject>>* Vehicles = VehiclesBySegmentKey.Find(SegmentKey);
		if (Vehicles == nullptr)
		{
			return;
		}

		Vehicles->Remove(VehicleKey);
		if (Vehicles->IsEmpty())
		{
			VehiclesBySegmentKey.Remove(SegmentKey);
		}
	}

	TMap<TObjectKey<UObject>, FString> SegmentKeyByVehicle;
	TMap<FString, TSet<TObjectKey<UObject>>> VehiclesBySegmentKey;
};

}
