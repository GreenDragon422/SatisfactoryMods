#pragma once

#include "CoreMinimal.h"
#include "PathFinderRouteTypes.h"

struct FVehiclePathNetworkSegmentData;
class UFGVehiclePathNetwork;
class UFGVehiclePathPreset;

namespace PathFinder::Vehicle
{
	struct FPathFinderVehicleContext;
}

namespace PathFinder::Routing
{

class FPathFinderTraceService
{
public:
	static FPathFinderRouteScanResult ScanRoute(const Vehicle::FPathFinderVehicleContext& Context, bool bIncludeDiagnostics = true);
	static FPathFinderLegResult TraceLeg(const Vehicle::FPathFinderVehicleContext& Context, const FPathFinderRouteLeg& Leg, bool bIncludeDiagnostics = true);
	static void CompletePathEndpoints(const FGuid& FromNodeGuid, const FGuid& ToNodeGuid, TArray<FGuid>& PathNodeGuids);

private:
	static void PopulateNetworkSummary(UFGVehiclePathNetwork* PathNetwork, const UFGVehiclePathPreset* VehiclePathPreset, FPathFinderLegResult& Result);
	static void RunIndependentSearch(UFGVehiclePathNetwork* PathNetwork, const UFGVehiclePathPreset* VehiclePathPreset, FPathFinderLegResult& Result);
	static bool TryResolveNodeLocation(UFGVehiclePathNetwork* PathNetwork, const FGuid& PathNodeGuid, FVector& NodeLocation);
	static void PopulateSampleWorldPoints(UFGVehiclePathNetwork* PathNetwork, const FVehiclePathNetworkSegmentData& SegmentData, FPathFinderPaintSample& PaintSample);
	static void BuildSuccessfulPathSamples(UFGVehiclePathNetwork* PathNetwork, const TArray<FGuid>& PathNodeGuids, TArray<FPathFinderPaintSample>& PaintSamples);
	static void BuildReachableSamples(UFGVehiclePathNetwork* PathNetwork, const FGuid& StartNodeGuid, const UFGVehiclePathPreset* VehiclePathPreset, TArray<FPathFinderPaintSample>& PaintSamples);
	static void NormalizeSamples(TArray<FPathFinderPaintSample>& PaintSamples);
};
}
