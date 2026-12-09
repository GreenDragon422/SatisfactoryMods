#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "PathFinderInputTrace.h"
#include "PathFinderRouteOverlayRenderer.h"
#include "PathFinderTrafficLoad.h"
#include "PathFinderVehicleRouteCache.h"
#include "PathFinderVehicleSegmentOccupancy.h"
#include "PathFinderVehicleTracingMode.h"

class IConsoleObject;
class FOutputDevice;
class APlayerController;
class UWorld;
namespace PathFinder::Vehicle { class FPathFinderTracingMembership; class FPathFinderTracingVehicleJob; }
class AFGWheeledVehicleIdentifier;
class AFGVehiclePathSegment;

namespace PathFinder::Console
{

class FPathFinderConsoleCommands
{
public:
	FPathFinderConsoleCommands();
	~FPathFinderConsoleCommands();
	void Register();
	void Unregister();
	void SetVehicleTracingMode(RouteOverlay::EPathFinderVehicleTracingMode Mode, UWorld* World);
	bool SetNetworkTrafficUnlimitedRange(bool bUnlimited, UWorld* World);
	void NotifyVehicleRouteChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	void NotifyVehicleRemoved(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	void NotifyVehicleSegmentChanged(AFGWheeledVehicleIdentifier* VehicleIdentifier, const FGuid& FromPathNodeGuid, const FGuid& ToPathNodeGuid);
	void NotifyVehiclePathSegmentChanged(AFGVehiclePathSegment* SegmentActor);
	void NotifyVehiclePathSegmentRemoved(AFGVehiclePathSegment* SegmentActor);

private:
	TArray<IConsoleObject*> RegisteredCommands;
	TUniquePtr<FPathFinderInputTrace> InputTrace;
	FTSTicker::FDelegateHandle StationVehicleTrackerTickerHandle;
	FTSTicker::FDelegateHandle VehicleTracingTickerHandle;
	FString StationVehicleTrackerQuery;
	bool bStationVehicleTrackerEnabled{false};
	bool bVehicleTracingEnabled{false};
	bool bNetworkUsageTracingEnabled{false};
	bool bNetworkTrafficTracingEnabled{false};
	bool bNetworkTrafficUnlimitedRange{false};
	bool bVehicleTracingHasTicked{false};
	bool bLastVehicleTracingHadWorld{false};
	bool bLastVehicleTracingHadPlayer{false};
	bool bLastVehicleTracingHadVehicleSubsystem{false};
	bool bVehicleTracingRouteMembershipChanged{false};
	bool bVehicleTracingRouteCacheInitialized{false};
	bool bVehicleTracingRouteRebuildRequested{false};
	int32 VehicleTracingWorkPhase{0};
	bool bVehicleTracingRenderWorkActive{false};
	bool bVehicleTracingRenderWorkIsNetwork{false};
	bool bVehicleTracingRenderWorkIsTraffic{false};
	bool bVehicleTracingRenderSnapshotComplete{false};
	TArray<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> VehicleTracingInitialRefreshVehicles;
	TSet<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> VehicleTracingPendingVehicleRefreshes;
	TSet<TObjectKey<AFGWheeledVehicleIdentifier>> VehicleTracingPendingRemovals;
	TSet<TObjectKey<AFGWheeledVehicleIdentifier>> VehicleTracingRemovedVehicleKeys;
	TOptional<TObjectKey<AFGWheeledVehicleIdentifier>> VehicleTracingActiveJobKey;
	TUniquePtr<Vehicle::FPathFinderTracingVehicleJob> VehicleTracingActiveJob;
	int32 VehicleTracingSnapshotCursor{0};
	int32 VehicleTracingSnapshotExpectedCount{INDEX_NONE};
	bool bVehicleTracingSnapshotComplete{false};
	int32 VehicleTracingInitialRefreshCursor{0};
	int32 VehicleTracingRenderCursor{0};
	struct FNetworkTrafficCandidate
	{
		FString Key;
		double DistanceSquared;
	};
	TArray<FString> NetworkTrafficScanKeys;
	TArray<FNetworkTrafficCandidate> NetworkTrafficCandidates;
	int32 NetworkTrafficScanCursor{0};
	bool bNetworkTrafficScanComplete{false};
	FVector NetworkTrafficScanLocation{FVector::ZeroVector};
	bool bNetworkTrafficHasScanLocation{false};
	int32 VehicleTracingRenderKeyCount{0};
	int32 VehicleTracingPruneCursor{0};
	int32 VehicleTracingPruneEnd{0};
	double LastVehicleTracingSliceMilliseconds{0.0};
	double MaxVehicleTracingSliceMilliseconds{0.0};
	double LastVehicleTracingInitialSnapshotMilliseconds{0.0};
	double NextVehicleTracingRefreshSeconds{0.0};
	int32 StationVehicleTrackerLastMatchCount{INDEX_NONE};
	RouteOverlay::FPathFinderTrafficLoadHistory VehicleTracingLoadHistory;
	TUniquePtr<Vehicle::FPathFinderTracingMembership> VehicleTracingRouteCache;
	Vehicle::FPathFinderVehicleSegmentOccupancy VehicleTracingSegmentOccupancy;
	TWeakObjectPtr<UWorld> VehicleTracingWorld;
	TWeakObjectPtr<UWorld> VehicleTracingBoundWorld;
	RouteOverlay::FPathFinderRouteOverlayRenderer RouteOverlayRenderer;
	int32 LastVehicleTracingVehiclesScanned{0};
	int32 LastVehicleTracingValidRoutes{0};
	int32 LastVehicleTracingRouteLegs{0};
	int32 LastVehicleTracingPaintSamples{0};
	int32 LastVehicleTracingCandidateSegments{0};
	int32 LastVehicleTracingDrawAttempts{0};
	int32 LastVehicleTracingDrawnSegments{0};
	int32 LastVehicleTracingFailedDraws{0};
	int32 LastVehicleTracingActiveRenderStates{0};
	int32 LastVehicleTracingDrawnHiddenOwners{0};
	FString LastNetworkTrafficDiagnosticState;
	double LastNetworkTrafficCompleteWriteSeconds{0.0};

	UWorld* ResolveWorld() const;
	void WriteNetworkTrafficDiagnostic(const TCHAR* Phase, UWorld* World, APlayerController* PlayerController, bool bHasSubsystem);
	void ResetVehicleTracingRenderWork();
	void ScheduleVehicleTracingRouteRebuild();
	void ClearVehicleTracingMembership();
	bool TickVehicleTracingRenderWork(UWorld* World, APlayerController* PlayerController, const Vehicle::FPathFinderVehicleRouteCacheUpdateResult& RouteCacheResult, double TickStartSeconds);

	void RegisterCommand(IConsoleObject* ConsoleObject);
	void LocatorFixtureWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void RouteHoverWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void Help() const;
	void HelpWithOutput(FOutputDevice& Output) const;
	void HelpInternal(FOutputDevice* Output) const;
	void GiveControlToolWithOutput(FOutputDevice& Output) const;
	void TriggerControlToolSecondaryWithOutput(FOutputDevice& Output) const;
	void ShowVehicleContext() const;
	void ShowRoute() const;
	void ScanRoute() const;
	void FindVehiclesForStation(const TArray<FString>& Args) const;
	void FindVehiclesForStationWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void FindVehiclesForStationInternal(const TArray<FString>& Args, FOutputDevice* Output) const;
	void TrackStationVehicles(const TArray<FString>& Args);
	void TrackStationVehiclesWithOutput(const TArray<FString>& Args, FOutputDevice& Output);
	void TrackStationVehiclesInternal(const TArray<FString>& Args, FOutputDevice* Output);
	void SetVehicleTracingWithOutput(const TArray<FString>& Args, FOutputDevice& Output);
	void SetVehicleTracingInternal(const TArray<FString>& Args, FOutputDevice* Output);
	void ApplyVehicleTracingMode(RouteOverlay::EPathFinderVehicleTracingMode Mode, FOutputDevice* Output, UWorld* World);
	void WriteVehicleTracingStatus(FOutputDevice* Output) const;
	void ShowNearestTrafficLabelWithOutput(FOutputDevice& Output) const;
	void MoveToNearestTrafficLabelWithOutput(FOutputDevice& Output) const;
	void TraceLeg(const TArray<FString>& Args) const;
	void ToggleMapWithOutput(FOutputDevice& Output) const;
	void ShowRouteMapStatusWithOutput(FOutputDevice& Output) const;
	void ShowRouteMapAlphaStatusWithOutput(FOutputDevice& Output) const;
	void ShowRouteMapTileStatusWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void SetRouteMapVisibilityWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void SetRouteMapLayerOpacityWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void SetRouteMapLayerOrderWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void ClearRouteMapWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void ClearRouteMapTileWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void ClearUnoccupiedRouteMapTilesWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void RedrawRouteMapTileWithOutput(const TArray<FString>& Args, FOutputDevice& Output) const;
	void RedrawOccupiedRouteMapTilesWithOutput(FOutputDevice& Output) const;
	void SetInputTrace(const TArray<FString>& Args);
	void Clear();
	void ClearWithOutput(FOutputDevice& Output);

	bool TickStationVehicleTracker(float DeltaSeconds);
	void StopStationVehicleTracker();
	bool TickVehicleTracing(float DeltaSeconds);
	void StopVehicleTracing();
};
}
