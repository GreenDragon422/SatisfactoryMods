#include "PathFinderRouteMapSubsystem.h"


using namespace PathFinder::RouteMap;
using namespace PathFinder::Routing;
using namespace PathFinder::Vehicle;

#include "Components/SplineComponent.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "PathFinderRouteMapProjection.h"
#include "PathFinderRouteMapRenderer.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"

#define PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(Message) \
	do \
	{ \
	} while (false)

#define PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(Format, ...) \
	do \
	{ \
	} while (false)

namespace PathFinder::RouteMap::Subsystem
{
	constexpr float RouteMapSplineSampleIntervalCentimeters = 1000.0f;
	constexpr double RouteMapWorkBudgetSeconds = 0.002;

	FString MakePathSegmentKey(const FGuid& FirstNodeGuid, const FGuid& SecondNodeGuid)
	{
		if (!FirstNodeGuid.IsValid() || !SecondNodeGuid.IsValid())
		{
			return FString();
		}

		const FString FirstNodeText = FirstNodeGuid.ToString(EGuidFormats::DigitsWithHyphens);
		const FString SecondNodeText = SecondNodeGuid.ToString(EGuidFormats::DigitsWithHyphens);
		return FirstNodeText < SecondNodeText
			? FirstNodeText + TEXT("<->") + SecondNodeText
			: SecondNodeText + TEXT("<->") + FirstNodeText;
	}

	FString MakePathSegmentKey(const AFGVehiclePathSegment* PathSegment)
	{
		if (PathSegment == nullptr)
		{
			return FString();
		}

		const AFGVehiclePathNode* EndNode = PathSegment->GetEndNode();
		return MakePathSegmentKey(
			PathSegment->GetStartPathNodeGuid(),
			EndNode != nullptr ? EndNode->GetPathNodeGUID() : FGuid());
	}

	bool ParseRouteCacheSegmentKey(const FString& RouteSegmentKey, FGuid& FromNodeGuid, FGuid& ToNodeGuid)
	{
		FString FromNodeText;
		FString ToNodeText;
		return RouteSegmentKey.Split(TEXT("->"), &FromNodeText, &ToNodeText) &&
			FGuid::Parse(FromNodeText, FromNodeGuid) &&
			FGuid::Parse(ToNodeText, ToNodeGuid);
	}

	void SampleSpline(const USplineComponent* SplineComponent, TArray<FVector>& WorldPoints)
	{
		WorldPoints.Empty();
		if (SplineComponent == nullptr || SplineComponent->GetNumberOfSplinePoints() < 2)
		{
			return;
		}

		const float SplineLength = SplineComponent->GetSplineLength();
		const int32 SegmentCount = FMath::Max(1, FMath::CeilToInt(SplineLength / RouteMapSplineSampleIntervalCentimeters));
		WorldPoints.Reserve(SegmentCount + 1);
		for (int32 SampleIndex = 0; SampleIndex <= SegmentCount; ++SampleIndex)
		{
			const float DistanceAlongSpline = SplineLength * static_cast<float>(SampleIndex) / static_cast<float>(SegmentCount);
			WorldPoints.Add(SplineComponent->GetLocationAtDistanceAlongSpline(DistanceAlongSpline, ESplineCoordinateSpace::World));
		}
	}

	void BuildNetworkSegmentWorldPoints(
		UFGVehiclePathNetwork* PathNetwork,
		const FVehiclePathNetworkSegmentData& SegmentData,
		USplineComponent* SamplingSpline,
		TArray<FVector>& WorldPoints)
	{
		WorldPoints.Empty();
		if (PathNetwork == nullptr)
		{
			return;
		}

		if (SamplingSpline != nullptr && SegmentData.SplinePoints.Num() > 1)
		{
			SamplingSpline->SetSplineData(SegmentData.SplinePoints, ESplineCoordinateSpace::World);
			SampleSpline(SamplingSpline, WorldPoints);
			if (WorldPoints.Num() > 1)
			{
				return;
			}
		}

		const TArray<FVehiclePathNetworkNodeData>& PathNodes = PathNetwork->GetPathNodes();
		if (PathNodes.IsValidIndex(SegmentData.FromNodeIndex))
		{
			WorldPoints.Add(PathNodes[SegmentData.FromNodeIndex].PathNodeLocation);
		}
		if (PathNodes.IsValidIndex(SegmentData.ToNodeIndex))
		{
			WorldPoints.Add(PathNodes[SegmentData.ToNodeIndex].PathNodeLocation);
		}
	}

}

using namespace PathFinder::RouteMap::Subsystem;

void UPathFinderRouteMapSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
}

void UPathFinderRouteMapSubsystem::Deinitialize()
{
	PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=subsystem_deinitializing"));
	RouteSnapshot.Reset();
	VehicleRouteCache.Clear();
	PendingPathSegmentRefreshes.Empty();
	PendingPathSegmentRemovals.Empty();
	PendingVehicleRouteRefreshes.Empty();
	PendingVehicleRemovals.Empty();
	InitialVehicles.Empty();
	InitialPathNetworks.Empty();
	SamplingSpline = nullptr;
	RouteTileIndex.Reset();
	RenderAssignedSegmentKeys.Empty();
	RenderAssignedSamplesBySegmentKey.Empty();
	PendingInitializationTileClears.Empty();
	PendingDiagnosticTileClears.Empty();
	ResetActiveDirtyTile();
	RenderTarget = nullptr;
	CachedWorld.Reset();
	Super::Deinitialize();
}

void UPathFinderRouteMapSubsystem::Tick(float DeltaTime)
{
	(void)DeltaTime;
	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

	if (CachedWorld.Get() != World)
	{
		return;
	}

	const double WorkDeadline = FPlatformTime::Seconds() + RouteMapWorkBudgetSeconds;
	while (FPlatformTime::Seconds() < WorkDeadline)
	{
		if (!ProcessOnePendingDataItem(World))
		{
			break;
		}
	}

	while (!HasPendingDataWork() && RenderTarget != nullptr && FPlatformTime::Seconds() < WorkDeadline)
	{
		if (ProcessOneInitializationTileClear())
		{
			continue;
		}
		if (ProcessOneDiagnosticTileClear())
		{
			continue;
		}
		if (!bRouteLayerVisible || !ProcessOneDirtyTileWorkItem())
		{
			break;
		}
	}
}

TStatId UPathFinderRouteMapSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UPathFinderRouteMapSubsystem, STATGROUP_Tickables);
}

bool UPathFinderRouteMapSubsystem::IsTickable() const
{
	return !IsTemplate() &&
		(HasPendingDataWork() ||
			(RenderTarget != nullptr && !PendingInitializationTileClears.IsEmpty()) ||
			(RenderTarget != nullptr && !PendingDiagnosticTileClears.IsEmpty()) ||
			(RenderTarget != nullptr && bRouteLayerVisible &&
				(ActiveDirtyTileIndex != INDEX_NONE || RouteTileIndex.GetPendingDirtyTileCount() > 0)));
}

UWorld* UPathFinderRouteMapSubsystem::GetTickableGameObjectWorld() const
{
	return GetWorld();
}

void UPathFinderRouteMapSubsystem::NotifyWorldReady(UWorld* World)
{
	if (World != nullptr && World->GetNetMode() != NM_DedicatedServer)
	{
		ResetForWorld(World);
	}
}

UCanvasRenderTarget2D* UPathFinderRouteMapSubsystem::AcquireRenderTarget()
{
	if (RenderTarget == nullptr)
	{
		PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=render_target_create_started"));
		RenderTarget = UCanvasRenderTarget2D::CreateCanvasRenderTarget2D(
			this,
			UCanvasRenderTarget2D::StaticClass(),
			FPathFinderRouteMapProjection::TextureSize,
			FPathFinderRouteMapProjection::TextureSize);
		if (RenderTarget != nullptr)
		{
			RenderTarget->ClearColor = FLinearColor::Transparent;
			RenderTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA8;
			RenderTarget->Filter = TF_Bilinear;
			RenderTarget->UpdateResourceImmediate(true);
			RouteTileIndex.DiscardDirtyTilesExceptOccupied();
			PendingInitializationTileClears.Empty();
			for (int32 TileIndex = 0; TileIndex < RouteTileIndex.GetTileCount(); ++TileIndex)
			{
				PendingInitializationTileClears.Add(TileIndex);
			}
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=render_target_created size=%dx%d initializationTiles=%d dirtyTiles=%d"),
				RenderTarget->SizeX,
				RenderTarget->SizeY,
				PendingInitializationTileClears.Num(),
				RouteTileIndex.GetPendingDirtyTileCount());
		}
		else
		{
			PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=render_target_create_failed"));
		}
	}
	return RenderTarget;
}

void UPathFinderRouteMapSubsystem::RequestPathSegmentRefresh(AFGVehiclePathSegment* PathSegment)
{
	if (PathSegment != nullptr)
	{
		PendingPathSegmentRefreshes.Add(PathSegment);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=segment_refresh_queued segment=%s pendingRefreshes=%d"),
			*MakePathSegmentKey(PathSegment),
			PendingPathSegmentRefreshes.Num());
	}
}

void UPathFinderRouteMapSubsystem::RequestPathSegmentRemoval(AFGVehiclePathSegment* PathSegment)
{
	const FString SegmentKey = MakePathSegmentKey(PathSegment);
	if (!SegmentKey.IsEmpty())
	{
		PendingPathSegmentRemovals.Add(SegmentKey);
		PendingPathSegmentRefreshes.Remove(PathSegment);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=segment_removal_queued segment=%s pendingRemovals=%d"),
			*SegmentKey,
			PendingPathSegmentRemovals.Num());
	}
	else
	{
		PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=segment_removal_rejected reason=invalid_segment_key"));
	}
}

void UPathFinderRouteMapSubsystem::RequestVehicleRouteRefresh(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (VehicleIdentifier != nullptr)
	{
		PendingVehicleRemovals.Remove(TObjectKey<AFGWheeledVehicleIdentifier>(VehicleIdentifier));
		PendingVehicleRouteRefreshes.Add(VehicleIdentifier);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=vehicle_route_refresh_queued vehicle=%s pendingVehicleRefreshes=%d"),
			*GetNameSafe(VehicleIdentifier),
			PendingVehicleRouteRefreshes.Num());
	}
}

void UPathFinderRouteMapSubsystem::RequestVehicleRemoval(AFGWheeledVehicleIdentifier* VehicleIdentifier)
{
	if (VehicleIdentifier != nullptr)
	{
		PendingVehicleRouteRefreshes.Remove(VehicleIdentifier);
		PendingVehicleRemovals.Add(TObjectKey<AFGWheeledVehicleIdentifier>(VehicleIdentifier));
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=vehicle_removal_queued vehicle=%s pendingVehicleRemovals=%d"),
			*GetNameSafe(VehicleIdentifier),
			PendingVehicleRemovals.Num());
	}
}

bool UPathFinderRouteMapSubsystem::IsRouteLayerVisible() const
{
	return bRouteLayerVisible;
}

bool UPathFinderRouteMapSubsystem::IsRenderTargetAvailable() const
{
	return bRenderTargetAvailable;
}

int32 UPathFinderRouteMapSubsystem::GetRouteSegmentCount() const
{
	return RouteSnapshot.GetWorldPointsBySegmentKey().Num();
}

int32 UPathFinderRouteMapSubsystem::GetRoutePointCount() const
{
	int32 PointCount = 0;
	for (const TPair<FString, TArray<FVector>>& RouteSegmentEntry : RouteSnapshot.GetWorldPointsBySegmentKey())
	{
		PointCount += RouteSegmentEntry.Value.Num();
	}
	return PointCount;
}

int32 UPathFinderRouteMapSubsystem::GetPendingRefreshCount() const
{
	return PendingPathSegmentRefreshes.Num();
}

int32 UPathFinderRouteMapSubsystem::GetPendingRemovalCount() const
{
	return PendingPathSegmentRemovals.Num();
}

bool UPathFinderRouteMapSubsystem::IsInitialPopulationRequested() const
{
	return bInitialPopulationRequested;
}

bool UPathFinderRouteMapSubsystem::IsRedrawPending() const
{
	return ActiveDirtyTileIndex != INDEX_NONE || RouteTileIndex.GetPendingDirtyTileCount() > 0;
}

FIntPoint UPathFinderRouteMapSubsystem::GetRenderTargetSize() const
{
	return RenderTarget != nullptr
		? FIntPoint(RenderTarget->SizeX, RenderTarget->SizeY)
		: FIntPoint::ZeroValue;
}

int32 UPathFinderRouteMapSubsystem::GetPendingDirtyTileCount() const
{
	return RouteTileIndex.GetPendingDirtyTileCount() + (ActiveDirtyTileIndex != INDEX_NONE ? 1 : 0);
}

int32 UPathFinderRouteMapSubsystem::GetPendingDiagnosticTileClearCount() const
{
	return PendingDiagnosticTileClears.Num();
}

int32 UPathFinderRouteMapSubsystem::GetPendingInitializationTileClearCount() const
{
	return PendingInitializationTileClears.Num();
}

int32 UPathFinderRouteMapSubsystem::GetTileCountPerAxis() const
{
	return RouteTileIndex.GetTileCountPerAxis();
}

int32 UPathFinderRouteMapSubsystem::GetTileSegmentCount(const int32 TileIndex) const
{
	TArray<FString> SegmentKeys;
	RouteTileIndex.GetSegmentKeysForTile(TileIndex, SegmentKeys);
	return SegmentKeys.Num();
}

void UPathFinderRouteMapSubsystem::ToggleRouteLayerVisibility()
{
	SetRouteLayerVisible(!bRouteLayerVisible);
}

void UPathFinderRouteMapSubsystem::SetRouteLayerVisible(bool bVisible)
{
	if (bRouteLayerVisible == bVisible)
	{
		return;
	}

	bRouteLayerVisible = bVisible;
	OnVisibilityChanged.Broadcast(bRouteLayerVisible);
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=route_layer_visibility_changed visible=%s"), bRouteLayerVisible ? TEXT("true") : TEXT("false"));
}

void UPathFinderRouteMapSubsystem::RequestOccupiedTileRedraw()
{
	RouteTileIndex.MarkAllOccupiedTilesDirty();
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=occupied_tile_redraw_queued pendingDirtyTiles=%d"),
		RouteTileIndex.GetPendingDirtyTileCount());
}

void UPathFinderRouteMapSubsystem::RequestTileRedraw(const int32 TileIndex)
{
	if (TileIndex < 0 || TileIndex >= RouteTileIndex.GetTileCount())
	{
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=tile_redraw_rejected tile=%d reason=out_of_range"), TileIndex);
		return;
	}

	RouteTileIndex.MarkTileDirty(TileIndex);
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=tile_redraw_queued tile=%d pendingDirtyTiles=%d"),
		TileIndex,
		RouteTileIndex.GetPendingDirtyTileCount());
}

void UPathFinderRouteMapSubsystem::RequestTileClear(const int32 TileIndex, const FLinearColor& ClearColor)
{
	if (TileIndex >= 0 && TileIndex < RouteTileIndex.GetTileCount())
	{
		PendingDiagnosticTileClears.Add(TileIndex, ClearColor);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=diagnostic_tile_clear_queued tile=%d pendingDiagnosticClears=%d"),
			TileIndex,
			PendingDiagnosticTileClears.Num());
	}
	else
	{
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=diagnostic_tile_clear_rejected tile=%d reason=out_of_range"), TileIndex);
	}
}

void UPathFinderRouteMapSubsystem::RequestUnoccupiedTileClear(const FLinearColor& ClearColor)
{
	PendingDiagnosticTileClears.Empty();
	for (int32 TileIndex = 0; TileIndex < RouteTileIndex.GetTileCount(); ++TileIndex)
	{
		TArray<FString> SegmentKeys;
		RouteTileIndex.GetSegmentKeysForTile(TileIndex, SegmentKeys);
		if (SegmentKeys.IsEmpty())
		{
			PendingDiagnosticTileClears.Add(TileIndex, ClearColor);
		}
	}
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=unoccupied_tile_clears_queued pendingDiagnosticClears=%d"),
		PendingDiagnosticTileClears.Num());
}

void UPathFinderRouteMapSubsystem::ResetForWorld(UWorld* World)
{
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=world_reset_started world=%s"),
		World != nullptr ? *World->GetName() : TEXT("null"));
	if (bRenderTargetAvailable)
	{
		bRenderTargetAvailable = false;
		OnAvailabilityChanged.Broadcast(false);
	}
	CachedWorld = World;
	RenderTarget = nullptr;
	RouteSnapshot.Reset();
	VehicleRouteCache.Clear();
	RouteTileIndex.Reset();
	RenderAssignedSegmentKeys.Empty();
	RenderAssignedSamplesBySegmentKey.Empty();
	PendingInitializationTileClears.Empty();
	PendingDiagnosticTileClears.Empty();
	ResetActiveDirtyTile();
	PendingPathSegmentRefreshes.Empty();
	PendingPathSegmentRemovals.Empty();
	PendingVehicleRouteRefreshes.Empty();
	PendingVehicleRemovals.Empty();
	InitialVehicles.Empty();
	InitialPathNetworks.Empty();
	InitialVehicleIndex = 0;
	InitialPathNetworkIndex = 0;
	InitialPathSegmentIndex = 0;
	SamplingSpline = NewObject<USplineComponent>(this, NAME_None, RF_Transient);
	AFGVehicleSubsystem* VehicleSubsystem = AFGVehicleSubsystem::Get(World);
	if (VehicleSubsystem != nullptr)
	{
		for (AFGWheeledVehicleIdentifier* VehicleIdentifier : VehicleSubsystem->GetAllVehicles())
		{
			InitialVehicles.Add(VehicleIdentifier);
		}
		for (UFGVehiclePathNetwork* PathNetwork : VehicleSubsystem->GetAllPathNetworks())
		{
			InitialPathNetworks.Add(PathNetwork);
		}
	}
	bInitialPopulationRequested = true;
	bInitialVehiclePopulationRequested = true;
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=world_reset_completed vehicles=%d networks=%d"),
		InitialVehicles.Num(),
		InitialPathNetworks.Num());
}

bool UPathFinderRouteMapSubsystem::HasPendingDataWork() const
{
	return bInitialPopulationRequested ||
		bInitialVehiclePopulationRequested ||
		!PendingPathSegmentRefreshes.IsEmpty() ||
		!PendingPathSegmentRemovals.IsEmpty() ||
		!PendingVehicleRouteRefreshes.IsEmpty() ||
		!PendingVehicleRemovals.IsEmpty();
}

bool UPathFinderRouteMapSubsystem::ProcessOneInitialVehicle(UWorld* World)
{
	while (InitialVehicleIndex < InitialVehicles.Num())
	{
		AFGWheeledVehicleIdentifier* VehicleIdentifier = InitialVehicles[InitialVehicleIndex++].Get();
		if (VehicleIdentifier != nullptr)
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=initial_vehicle_route_refresh_started vehicle=%s"),
				*GetNameSafe(VehicleIdentifier));
			VehicleRouteCache.RefreshVehicle(
				World,
				World->GetFirstPlayerController(),
				VehicleIdentifier);
			RefreshAssignedRenderData(VehicleRouteCache.ConsumeDirtySegmentKeys());
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=initial_vehicle_route_refresh_completed vehicle=%s"),
				*GetNameSafe(VehicleIdentifier));
			return true;
		}
	}
	bInitialVehiclePopulationRequested = false;
	InitialVehicles.Empty();
	return false;
}

bool UPathFinderRouteMapSubsystem::ProcessOneInitialPathSegment()

{
	while (InitialPathNetworkIndex < InitialPathNetworks.Num())
	{
		UFGVehiclePathNetwork* PathNetwork = InitialPathNetworks[InitialPathNetworkIndex].Get();
		if (PathNetwork == nullptr || InitialPathSegmentIndex >= PathNetwork->GetPathSegments().Num())
		{
			++InitialPathNetworkIndex;
			InitialPathSegmentIndex = 0;
			continue;
		}

		const FVehiclePathNetworkSegmentData& SegmentData = PathNetwork->GetPathSegments()[InitialPathSegmentIndex++];
		const TArray<FVehiclePathNetworkNodeData>& PathNodes = PathNetwork->GetPathNodes();
		if (!PathNodes.IsValidIndex(SegmentData.FromNodeIndex) || !PathNodes.IsValidIndex(SegmentData.ToNodeIndex))
		{
			return true;
		}

		const FString SegmentKey = MakePathSegmentKey(
			PathNodes[SegmentData.FromNodeIndex].PathNodeGuid,
			PathNodes[SegmentData.ToNodeIndex].PathNodeGuid);
		TArray<FVector> WorldPoints;
		BuildNetworkSegmentWorldPoints(PathNetwork, SegmentData, SamplingSpline, WorldPoints);
		if (!SegmentKey.IsEmpty() && WorldPoints.Num() > 1)
		{
			if (RouteSnapshot.UpdateSegment(SegmentKey, WorldPoints))
			{
				ReindexSegment(SegmentKey);
				PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
					TEXT("event=initial_segment_indexed segment=%s points=%d pendingDirtyTiles=%d"),
					*SegmentKey,
					WorldPoints.Num(),
					RouteTileIndex.GetPendingDirtyTileCount());
			}
		}
		return true;
	}
	bInitialPopulationRequested = false;
	InitialPathNetworks.Empty();
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=initial_population_completed segments=%d pendingDirtyTiles=%d"),
		RouteSnapshot.GetWorldPointsBySegmentKey().Num(),
		RouteTileIndex.GetPendingDirtyTileCount());
	return false;
}

bool UPathFinderRouteMapSubsystem::ProcessOnePendingDataItem(UWorld* World)
{
	if (bInitialVehiclePopulationRequested && ProcessOneInitialVehicle(World))
	{
		return true;
	}
	if (bInitialPopulationRequested && ProcessOneInitialPathSegment())
	{
		return true;
	}

	if (!PendingVehicleRemovals.IsEmpty())
	{
		TSet<TObjectKey<AFGWheeledVehicleIdentifier>>::TIterator Iterator = PendingVehicleRemovals.CreateIterator();
		const TObjectKey<AFGWheeledVehicleIdentifier> VehicleKey = *Iterator;
		Iterator.RemoveCurrent();
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=vehicle_removal_started vehicleKey=%u"), GetTypeHash(VehicleKey));
		VehicleRouteCache.RemoveVehicle(VehicleKey);
		RefreshAssignedRenderData(VehicleRouteCache.ConsumeDirtySegmentKeys());
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=vehicle_removal_completed vehicleKey=%u"), GetTypeHash(VehicleKey));
		return true;
	}

	if (!PendingVehicleRouteRefreshes.IsEmpty())
	{
		TSet<TWeakObjectPtr<AFGWheeledVehicleIdentifier>>::TIterator Iterator = PendingVehicleRouteRefreshes.CreateIterator();
		AFGWheeledVehicleIdentifier* VehicleIdentifier = Iterator->Get();
		Iterator.RemoveCurrent();
		if (VehicleIdentifier != nullptr)
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=vehicle_route_refresh_started vehicle=%s"),
				*GetNameSafe(VehicleIdentifier));
			VehicleRouteCache.RefreshVehicle(
				World,
				World->GetFirstPlayerController(),
				VehicleIdentifier);
			RefreshAssignedRenderData(VehicleRouteCache.ConsumeDirtySegmentKeys());
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=vehicle_route_refresh_completed vehicle=%s"),
				*GetNameSafe(VehicleIdentifier));
		}
		else
		{
			PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=vehicle_route_refresh_skipped reason=destroyed_vehicle"));
		}
		return true;
	}

	if (!PendingPathSegmentRemovals.IsEmpty())
	{
		TSet<FString>::TIterator Iterator = PendingPathSegmentRemovals.CreateIterator();
		const FString SegmentKey = *Iterator;
		Iterator.RemoveCurrent();
		if (RouteSnapshot.RemoveSegment(SegmentKey))
		{
			RouteTileIndex.RemoveSegment(SegmentKey);
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=segment_removed segment=%s pendingDirtyTiles=%d"),
				*SegmentKey,
				RouteTileIndex.GetPendingDirtyTileCount());
		}
		else
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=segment_removal_skipped segment=%s reason=not_in_snapshot"), *SegmentKey);
		}
		return true;
	}

	if (!PendingPathSegmentRefreshes.IsEmpty())
	{
		TSet<TWeakObjectPtr<AFGVehiclePathSegment>>::TIterator Iterator = PendingPathSegmentRefreshes.CreateIterator();
		AFGVehiclePathSegment* PathSegment = Iterator->Get();
		Iterator.RemoveCurrent();
		if (PathSegment == nullptr)
		{
			PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=segment_refresh_skipped reason=destroyed_segment"));
			return true;
		}

		const FString SegmentKey = MakePathSegmentKey(PathSegment);
		if (SegmentKey.IsEmpty())
		{
			PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE(TEXT("event=segment_refresh_skipped reason=invalid_segment_key"));
			return true;
		}

		TArray<FVector> WorldPoints;
		SampleSpline(PathSegment->GetSplineComponent(), WorldPoints);
		const bool bGeometryChanged = WorldPoints.Num() > 1
			? RouteSnapshot.UpdateSegment(SegmentKey, WorldPoints)
			: RouteSnapshot.RemoveSegment(SegmentKey);
		if (bGeometryChanged)
		{
			if (WorldPoints.Num() > 1)
			{
				ReindexSegment(SegmentKey);
			}
			else
			{
				RouteTileIndex.RemoveSegment(SegmentKey);
			}
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
				TEXT("event=segment_refresh_applied segment=%s points=%d pendingDirtyTiles=%d"),
				*SegmentKey,
				WorldPoints.Num(),
				RouteTileIndex.GetPendingDirtyTileCount());
		}
		else
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=segment_refresh_unchanged segment=%s points=%d"), *SegmentKey, WorldPoints.Num());
		}
		return true;
	}
	return false;
}

void UPathFinderRouteMapSubsystem::RefreshAssignedRenderData(const TSet<FString>& DirtyRouteSegmentKeys)
{
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=assigned_render_refresh_started dirtyRouteSegments=%d"), DirtyRouteSegmentKeys.Num());
	TMap<FString, TPair<FGuid, FGuid>> DirtyMapSegments;
	for (const FString& RouteSegmentKey : DirtyRouteSegmentKeys)
	{
		FGuid FromNodeGuid;
		FGuid ToNodeGuid;
		if (ParseRouteCacheSegmentKey(RouteSegmentKey, FromNodeGuid, ToNodeGuid))
		{
			DirtyMapSegments.FindOrAdd(MakePathSegmentKey(FromNodeGuid, ToNodeGuid)) = TPair<FGuid, FGuid>(FromNodeGuid, ToNodeGuid);
		}
	}

	const TMap<FString, FPathFinderPaintSample>& PaintSamplesByRouteSegmentKey = VehicleRouteCache.GetPaintSamplesBySegmentKey();
	for (const TPair<FString, TPair<FGuid, FGuid>>& DirtyMapSegment : DirtyMapSegments)
	{
		const FString& MapSegmentKey = DirtyMapSegment.Key;
		const FGuid& FromNodeGuid = DirtyMapSegment.Value.Key;
		const FGuid& ToNodeGuid = DirtyMapSegment.Value.Value;
		RenderAssignedSegmentKeys.Remove(MapSegmentKey);
		RenderAssignedSamplesBySegmentKey.Remove(MapSegmentKey);

		const FString ForwardRouteSegmentKey = FPathFinderVehicleRouteCache::MakeSegmentKey(FromNodeGuid, ToNodeGuid);
		const FString ReverseRouteSegmentKey = FPathFinderVehicleRouteCache::MakeSegmentKey(ToNodeGuid, FromNodeGuid);
		const FPathFinderPaintSample* ForwardSample = PaintSamplesByRouteSegmentKey.Find(ForwardRouteSegmentKey);
		const FPathFinderPaintSample* ReverseSample = PaintSamplesByRouteSegmentKey.Find(ReverseRouteSegmentKey);
		if (ForwardSample != nullptr)
		{
			RenderAssignedSegmentKeys.Add(MapSegmentKey);
			RenderAssignedSamplesBySegmentKey.Add(MapSegmentKey, *ForwardSample);
		}
		if (ReverseSample != nullptr)
		{
			RenderAssignedSegmentKeys.Add(MapSegmentKey);
			RenderAssignedSamplesBySegmentKey.Add(MapSegmentKey, *ReverseSample);
		}
		ReindexSegment(MapSegmentKey);
	}
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=assigned_render_refresh_completed dirtyMapSegments=%d assignedSegments=%d pendingDirtyTiles=%d"),
		DirtyMapSegments.Num(),
		RenderAssignedSegmentKeys.Num(),
		RouteTileIndex.GetPendingDirtyTileCount());
}

void UPathFinderRouteMapSubsystem::ReindexSegment(const FString& SegmentKey)
{
	const TArray<FVector>* WorldPoints = RouteSnapshot.GetWorldPointsBySegmentKey().Find(SegmentKey);
	if (WorldPoints == nullptr)
	{
		RouteTileIndex.RemoveSegment(SegmentKey);
		return;
	}

	TArray<TArray<FVector2D>> ProjectedPolylines;
	TArray<FVector2D>& ProjectedRoutePoints = ProjectedPolylines.AddDefaulted_GetRef();
	ProjectedRoutePoints.Reserve(WorldPoints->Num());
	for (const FVector& WorldPoint : *WorldPoints)
	{
		ProjectedRoutePoints.Add(FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoint));
	}

	TArray<FPathFinderPaintSample> AssignedSamples;
	RenderAssignedSamplesBySegmentKey.MultiFind(SegmentKey, AssignedSamples);
	for (const FPathFinderPaintSample& AssignedSample : AssignedSamples)
	{
		TArray<FVector2D>& ProjectedAssignedPoints = ProjectedPolylines.AddDefaulted_GetRef();
		ProjectedAssignedPoints.Reserve(AssignedSample.WorldPoints.Num());
		for (const FVector& WorldPoint : AssignedSample.WorldPoints)
		{
			ProjectedAssignedPoints.Add(FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoint));
		}
	}
	RouteTileIndex.UpdateSegment(SegmentKey, ProjectedPolylines);
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=segment_reindexed segment=%s polylines=%d pendingDirtyTiles=%d"),
		*SegmentKey,
		ProjectedPolylines.Num(),
		RouteTileIndex.GetPendingDirtyTileCount());
}

bool UPathFinderRouteMapSubsystem::ProcessOneInitializationTileClear()
{
	if (RenderTarget == nullptr || PendingInitializationTileClears.IsEmpty())
	{
		return false;
	}

	TSet<int32>::TIterator Iterator = PendingInitializationTileClears.CreateIterator();
	const int32 TileIndex = *Iterator;
	Iterator.RemoveCurrent();
	if (!FPathFinderRouteMapRenderer::ClearTile(
		this,
		RenderTarget,
		RouteTileIndex.GetTileRect(TileIndex),
		FLinearColor::Transparent))
	{
		PendingInitializationTileClears.Add(TileIndex);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=initialization_tile_clear_failed tile=%d"), TileIndex);
		return false;
	}
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=initialization_tile_cleared tile=%d remainingInitializationTiles=%d"),
		TileIndex,
		PendingInitializationTileClears.Num());

	if (PendingInitializationTileClears.IsEmpty())
	{
		bRenderTargetAvailable = true;
		OnAvailabilityChanged.Broadcast(true);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=render_target_initialization_completed pendingDirtyTiles=%d"),
			RouteTileIndex.GetPendingDirtyTileCount());
	}
	return true;
}

void UPathFinderRouteMapSubsystem::ResetActiveDirtyTile()
{
	ActiveDirtyTileSegmentKeys.Empty();
	ActiveDirtyTileIndex = INDEX_NONE;
	ActiveDirtyTileSegmentIndex = 0;
	bActiveDirtyTileCleared = false;
}

bool UPathFinderRouteMapSubsystem::ProcessOneDirtyTileWorkItem()
{
	if (RenderTarget == nullptr || !bRouteLayerVisible)
	{
		return false;
	}

	if (ActiveDirtyTileIndex == INDEX_NONE)
	{
		if (!RouteTileIndex.ConsumeOneDirtyTile(ActiveDirtyTileIndex))
		{
			return false;
		}
		RouteTileIndex.GetSegmentKeysForTile(ActiveDirtyTileIndex, ActiveDirtyTileSegmentKeys);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=tile_redraw_started tile=%d segments=%d pendingDirtyTiles=%d"),
			ActiveDirtyTileIndex,
			ActiveDirtyTileSegmentKeys.Num(),
			RouteTileIndex.GetPendingDirtyTileCount());
	}

	const FIntRect TileRect = RouteTileIndex.GetTileRect(ActiveDirtyTileIndex);
	if (!bActiveDirtyTileCleared)
	{
		if (!FPathFinderRouteMapRenderer::ClearTile(this, RenderTarget, TileRect, FLinearColor::Transparent))
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=tile_clear_failed tile=%d action=requeued"), ActiveDirtyTileIndex);
			RouteTileIndex.MarkTileDirty(ActiveDirtyTileIndex);
			ResetActiveDirtyTile();
			return false;
		}
		bActiveDirtyTileCleared = true;
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=tile_cleared tile=%d"), ActiveDirtyTileIndex);
		if (ActiveDirtyTileSegmentKeys.IsEmpty())
		{
			PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=tile_redraw_completed tile=%d segments=0"), ActiveDirtyTileIndex);
			ResetActiveDirtyTile();
		}
		return true;
	}

	if (!FPathFinderRouteMapRenderer::DrawSegment(
		this,
		RenderTarget,
		TileRect,
		ActiveDirtyTileSegmentKeys[ActiveDirtyTileSegmentIndex],
		RouteSnapshot,
		RenderAssignedSegmentKeys,
		RenderAssignedSamplesBySegmentKey))
	{
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=segment_draw_failed tile=%d segment=%s action=requeued"),
			ActiveDirtyTileIndex,
			*ActiveDirtyTileSegmentKeys[ActiveDirtyTileSegmentIndex]);
		RouteTileIndex.MarkTileDirty(ActiveDirtyTileIndex);
		ResetActiveDirtyTile();
		return false;
	}
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=segment_drawn tile=%d segment=%s segmentIndex=%d segmentCount=%d"),
		ActiveDirtyTileIndex,
		*ActiveDirtyTileSegmentKeys[ActiveDirtyTileSegmentIndex],
		ActiveDirtyTileSegmentIndex,
		ActiveDirtyTileSegmentKeys.Num());

	++ActiveDirtyTileSegmentIndex;
	if (ActiveDirtyTileSegmentIndex >= ActiveDirtyTileSegmentKeys.Num())
	{
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
			TEXT("event=tile_redraw_completed tile=%d segments=%d"),
			ActiveDirtyTileIndex,
			ActiveDirtyTileSegmentKeys.Num());
		ResetActiveDirtyTile();
	}
	return true;
}

bool UPathFinderRouteMapSubsystem::ProcessOneDiagnosticTileClear()
{
	if (RenderTarget == nullptr || PendingDiagnosticTileClears.IsEmpty())
	{
		return false;
	}

	TMap<int32, FLinearColor>::TIterator Iterator = PendingDiagnosticTileClears.CreateIterator();
	const int32 TileIndex = Iterator.Key();
	const FLinearColor ClearColor = Iterator.Value();
	Iterator.RemoveCurrent();
	const bool bClearingActiveDirtyTile = ActiveDirtyTileIndex == TileIndex;
	if (!FPathFinderRouteMapRenderer::ClearTile(
		this,
		RenderTarget,
		RouteTileIndex.GetTileRect(TileIndex),
		ClearColor))
	{
		PendingDiagnosticTileClears.Add(TileIndex, ClearColor);
		PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(TEXT("event=diagnostic_tile_clear_failed tile=%d action=requeued"), TileIndex);
		return false;
	}
	PATHFINDER_ROUTE_DRAWING_LOG_FORMAT(
		TEXT("event=diagnostic_tile_cleared tile=%d interruptedActiveRedraw=%s remainingDiagnosticClears=%d"),
		TileIndex,
		bClearingActiveDirtyTile ? TEXT("true") : TEXT("false"),
		PendingDiagnosticTileClears.Num());
	if (bClearingActiveDirtyTile)
	{
		ResetActiveDirtyTile();
	}
	return true;
}

FVector2D UPathFinderRouteMapSubsystem::ProjectWorldPoint(const FVector& WorldPoint)
{
	return FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoint);
}

#undef PATHFINDER_ROUTE_DRAWING_LOG_FORMAT
#undef PATHFINDER_ROUTE_DRAWING_LOG_MESSAGE
