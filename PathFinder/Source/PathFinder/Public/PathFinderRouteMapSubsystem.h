#pragma once

#include "CoreMinimal.h"
#include "PathFinderRouteMapSnapshot.h"
#include "PathFinderRouteMapTileIndex.h"
#include "PathFinderVehicleRouteCache.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "PathFinderRouteMapSubsystem.generated.h"

class UCanvasRenderTarget2D;
class USplineComponent;
class AFGVehiclePathSegment;
class UFGVehiclePathNetwork;
class AFGWheeledVehicleIdentifier;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPathFinderRouteMapVisibilityChanged, bool, bVisible);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FPathFinderRouteMapAvailabilityChanged, bool, bAvailable);

UCLASS()
class PATHFINDER_API UPathFinderRouteMapSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickable() const override;
	virtual UWorld* GetTickableGameObjectWorld() const override;

	void NotifyWorldReady(UWorld* World);
	UCanvasRenderTarget2D* AcquireRenderTarget();
	void RequestPathSegmentRefresh(AFGVehiclePathSegment* PathSegment);
	void RequestPathSegmentRemoval(AFGVehiclePathSegment* PathSegment);
	void RequestVehicleRouteRefresh(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	void RequestVehicleRemoval(AFGWheeledVehicleIdentifier* VehicleIdentifier);
	bool IsRouteLayerVisible() const;
	bool IsRenderTargetAvailable() const;
	int32 GetRouteSegmentCount() const;
	int32 GetRoutePointCount() const;
	int32 GetPendingRefreshCount() const;
	int32 GetPendingRemovalCount() const;
	bool IsInitialPopulationRequested() const;
	bool IsRedrawPending() const;
	FIntPoint GetRenderTargetSize() const;
	int32 GetPendingDirtyTileCount() const;
	int32 GetPendingInitializationTileClearCount() const;
	int32 GetPendingDiagnosticTileClearCount() const;
	int32 GetTileCountPerAxis() const;
	int32 GetTileSegmentCount(int32 TileIndex) const;
	void ToggleRouteLayerVisibility();
	void SetRouteLayerVisible(bool bVisible);
	void RequestOccupiedTileRedraw();
	void RequestTileRedraw(int32 TileIndex);
	void RequestTileClear(int32 TileIndex, const FLinearColor& ClearColor);
	void RequestUnoccupiedTileClear(const FLinearColor& ClearColor);

	UPROPERTY(BlueprintAssignable)
	FPathFinderRouteMapVisibilityChanged OnVisibilityChanged;

	UPROPERTY(BlueprintAssignable)
	FPathFinderRouteMapAvailabilityChanged OnAvailabilityChanged;


private:
	void ResetForWorld(UWorld* World);
	bool HasPendingDataWork() const;
	bool ProcessOnePendingDataItem(UWorld* World);
	bool ProcessOneInitialVehicle(UWorld* World);
	bool ProcessOneInitialPathSegment();
	void RefreshAssignedRenderData(const TSet<FString>& DirtyRouteSegmentKeys);
	void ReindexSegment(const FString& SegmentKey);
	void ResetActiveDirtyTile();
	bool ProcessOneInitializationTileClear();
	bool ProcessOneDirtyTileWorkItem();
	bool ProcessOneDiagnosticTileClear();
	static FVector2D ProjectWorldPoint(const FVector& WorldPoint);

	UPROPERTY(Transient)
	TObjectPtr<UCanvasRenderTarget2D> RenderTarget;

	TWeakObjectPtr<UWorld> CachedWorld;
	PathFinder::RouteMap::FPathFinderRouteMapSnapshot RouteSnapshot;
	PathFinder::Vehicle::FPathFinderVehicleRouteCache VehicleRouteCache;
	TSet<TWeakObjectPtr<AFGVehiclePathSegment>> PendingPathSegmentRefreshes;
	TSet<FString> PendingPathSegmentRemovals;
	TSet<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> PendingVehicleRouteRefreshes;
	TSet<TObjectKey<AFGWheeledVehicleIdentifier>> PendingVehicleRemovals;
	TArray<TWeakObjectPtr<AFGWheeledVehicleIdentifier>> InitialVehicles;
	TArray<TWeakObjectPtr<UFGVehiclePathNetwork>> InitialPathNetworks;
	int32 InitialVehicleIndex{0};
	int32 InitialPathNetworkIndex{0};
	int32 InitialPathSegmentIndex{0};
	UPROPERTY(Transient)
	TObjectPtr<USplineComponent> SamplingSpline;
	PathFinder::RouteMap::FPathFinderRouteMapTileIndex RouteTileIndex{8192, 512, 6.0f};
	TSet<FString> RenderAssignedSegmentKeys;
	TMultiMap<FString, PathFinder::Routing::FPathFinderPaintSample> RenderAssignedSamplesBySegmentKey;
	TSet<int32> PendingInitializationTileClears;
	TMap<int32, FLinearColor> PendingDiagnosticTileClears;
	TArray<FString> ActiveDirtyTileSegmentKeys;
	int32 ActiveDirtyTileIndex{INDEX_NONE};
	int32 ActiveDirtyTileSegmentIndex{0};
	bool bActiveDirtyTileCleared{false};
	bool bInitialPopulationRequested{false};
	bool bInitialVehiclePopulationRequested{false};
	bool bRouteLayerVisible{true};
	bool bRenderTargetAvailable{false};
};
