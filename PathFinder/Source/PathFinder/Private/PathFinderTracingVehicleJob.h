#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectKey.h"

class AFGWheeledVehicleIdentifier;
class UFGVehiclePathPreset;
class UWorld;

namespace PathFinder::Routing
{
class FPathFinderBudgetedLeg;
}

namespace PathFinder::Vehicle
{
class FPathFinderTracingMembership;

class FPathFinderTracingVehicleJob
{
public:
	FPathFinderTracingVehicleJob(FPathFinderTracingMembership& Membership, AFGWheeledVehicleIdentifier* Vehicle, bool bRemoval);
	FPathFinderTracingVehicleJob(FPathFinderTracingMembership& Membership, TObjectKey<AFGWheeledVehicleIdentifier> VehicleKey);
	~FPathFinderTracingVehicleJob();

	bool Step(double DeadlineSeconds);
	void Cancel();

private:
	bool IsCurrent() const;
	void RetireOne(TSet<FString>& Keys, TUniquePtr<TSet<FString>::TIterator>& Iterator);

	FPathFinderTracingMembership& Membership;
	TObjectKey<AFGWheeledVehicleIdentifier> VehicleKey;
	TWeakObjectPtr<AFGWheeledVehicleIdentifier> Vehicle;
	TWeakObjectPtr<UWorld> World;
	TWeakObjectPtr<const UFGVehiclePathPreset> Preset;
	int32 RouteChangelist = INDEX_NONE;
	int32 RouteCount = 0;
	int32 LegIndex = 0;
	TSet<FString> OldKeys;
	TSet<FString> NewKeys;
	TUniquePtr<TSet<FString>::TIterator> OldIterator;
	TUniquePtr<TSet<FString>::TIterator> NewIterator;
	TUniquePtr<Routing::FPathFinderBudgetedLeg> Leg;
	bool bRetiringOld = false;
	bool bCancelled = false;
	bool bDone = false;
};
}
