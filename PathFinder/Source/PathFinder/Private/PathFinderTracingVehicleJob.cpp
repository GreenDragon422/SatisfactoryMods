#include "PathFinderTracingVehicleJob.h"

#include "PathFinderBudgetedLeg.h"
#include "PathFinderTracingMembership.h"
#include "PathFinderVehicleRouteCache.h"
#include "HAL/PlatformTime.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicle.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"
#include "WheeledVehicles/FGVehiclePathPreset.h"

namespace PathFinder::Vehicle
{
FPathFinderTracingVehicleJob::FPathFinderTracingVehicleJob(
	FPathFinderTracingMembership& InMembership, AFGWheeledVehicleIdentifier* InVehicle, bool bRemoval)
	: Membership(InMembership), VehicleKey(InVehicle), Vehicle(InVehicle),
	  World(InVehicle != nullptr ? InVehicle->GetWorld() : nullptr),
	  OldKeys(Membership.TakeVehicle(VehicleKey)), bCancelled(bRemoval || InVehicle == nullptr)
{
	if (!bCancelled)
	{
		RouteChangelist = InVehicle->GetVehicleRouteChangelist();
		RouteCount = InVehicle->GetVehicleRoute().Num();
		AFGWheeledVehicle* Owner = InVehicle->GetOwnerVehicle();
		const UFGVehiclePathPreset* VehiclePreset = Owner != nullptr ? Owner->GetVehiclePathPreset() : nullptr;
		if (VehiclePreset == nullptr)
		{
			VehiclePreset = AFGWheeledVehicle::GetPathPathPresetForVehicleType(InVehicle->GetVehicleClass());
		}
		Preset = VehiclePreset;
		bRetiringOld = RouteCount < 2 || VehiclePreset == nullptr;
	}
}

FPathFinderTracingVehicleJob::FPathFinderTracingVehicleJob(
	FPathFinderTracingMembership& InMembership, TObjectKey<AFGWheeledVehicleIdentifier> InVehicleKey)
	: Membership(InMembership), VehicleKey(InVehicleKey), OldKeys(Membership.TakeVehicle(VehicleKey)), bCancelled(true)
{
}

FPathFinderTracingVehicleJob::~FPathFinderTracingVehicleJob() = default;

bool FPathFinderTracingVehicleJob::IsCurrent() const
{
	AFGWheeledVehicleIdentifier* CurrentVehicle = Vehicle.Get();
	return CurrentVehicle != nullptr && World.IsValid() && CurrentVehicle->GetWorld() == World.Get()
		&& CurrentVehicle->GetVehicleRouteChangelist() == RouteChangelist
		&& CurrentVehicle->GetVehicleRoute().Num() == RouteCount;
}

void FPathFinderTracingVehicleJob::Cancel()
{
	if (!bDone)
	{
		bCancelled = true;
		Leg.Reset();
	}
}

void FPathFinderTracingVehicleJob::RetireOne(TSet<FString>& Keys, TUniquePtr<TSet<FString>::TIterator>& Iterator)
{
	if (!Iterator)
	{
		Iterator = MakeUnique<TSet<FString>::TIterator>(Keys.CreateIterator());
	}
	if (*Iterator)
	{
		Membership.ReleaseEdge(**Iterator);
		Iterator->RemoveCurrent();
		++(*Iterator);
	}
}

bool FPathFinderTracingVehicleJob::Step(double DeadlineSeconds)
{
	while (!bDone && FPlatformTime::Seconds() < DeadlineSeconds)
	{
		if (!bCancelled && !IsCurrent())
		{
			Cancel();
		}
		if (bCancelled || bRetiringOld)
		{
			if (!OldKeys.IsEmpty())
			{
				RetireOne(OldKeys, OldIterator);
				continue;
			}
			if (bCancelled && !NewKeys.IsEmpty())
			{
				RetireOne(NewKeys, NewIterator);
				continue;
			}
			if (!bCancelled)
			{
				Membership.PutVehicle(VehicleKey, MoveTemp(NewKeys));
			}
			bDone = true;
			break;
		}

		if (Leg)
		{
			if (!Leg->Step(DeadlineSeconds, [this](const FGuid& From, const FGuid& To)
			{
				const FString Key = FPathFinderVehicleRouteCache::MakeSegmentKey(From, To);
				if (!NewKeys.Contains(Key))
				{
					if (OldKeys.Remove(Key) == 0)
					{
						Membership.AddEdge(Key, From, To);
					}
					NewKeys.Add(Key);
				}
			}))
			{
				return false;
			}
			Leg.Reset();
			++LegIndex;
			continue;
		}

		if (LegIndex >= RouteCount || !Preset.IsValid())
		{
			bRetiringOld = true;
			continue;
		}
		const TArray<FGuid>& Route = Vehicle->GetVehicleRoute();
		const FGuid From = Route[LegIndex];
		const FGuid To = Route[(LegIndex + 1) % RouteCount];
		AFGVehicleSubsystem* Subsystem = AFGVehicleSubsystem::Get(World.Get());
		UFGVehiclePathNetwork* Network = Subsystem != nullptr && From.IsValid() && To.IsValid()
			? Subsystem->FindNetworkByPathNodeGuid(From) : nullptr;
		if (Network == nullptr)
		{
			++LegIndex;
			continue;
		}
		Leg = MakeUnique<Routing::FPathFinderBudgetedLeg>(Network, Preset.Get(), From, To);
	}
	return bDone;
}
}
