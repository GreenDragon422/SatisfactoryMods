#pragma once

#include "CoreMinimal.h"
#include "PathFinderRouteMaintenance.h"

class AFGVehiclePathNode;
class AFGVehiclePathSegment;
struct FPathFinderRouteMaintenanceResult;

/**
 * Small, file-backed diagnostics for route-maintenance click transactions.  This
 * deliberately has no tick path and never participates in route mutation.
 */
struct FPathFinderMinimizeDiagnosticFixture
{
	struct FSegmentGeometry
	{
		FVector VehicleExtents = FVector::ZeroVector;
		float OverlapVehicleSpacing = 0.0f;
		float Length = 0.0f;
		TArray<FPathFinderMinimizeSplineSample> Samples;
	};

	float GreenLength = 0.0f;
	float OverlapStart = 0.0f;
	float OverlapEnd = 0.0f;
	/** Retained to parse schema-v1 captures; the partition planner does not use trim capacities. */
	float StartCapacity = 0.0f;
	float EndCapacity = 0.0f;
	float MinimumLength = 0.0f;
	float MaximumLength = 0.0f;
	FSegmentGeometry Green;
	TArray<FSegmentGeometry> Counterparts;
	bool bHasCdoLimits = false;
	bool bHasExpectedGeometryContact = false;
	bool bExpectedGeometryContact = false;
	bool bHasExpectedPlannerAcceptance = false;
	bool bExpectedPlannerAcceptance = false;
};

struct FPathFinderMinimizeDiagnosticReplay
{
	bool bGeometryContact = false;
	bool bPlannerAccepted = false;
	/** Sorted union of every replayed conservative contact span. */
	TArray<FPathFinderMinimizeContactInterval> ContactIntervals;
	float OverlapStart = 0.0f;
	float OverlapEnd = 0.0f;
	/** Bounded original-source offsets planned without changing replayed route geometry. */
	TArray<float> PlannedCutOffsets;
	FString FailureReason;
};

/** Immutable request metadata captured before route mutation for correlated diagnostics. */
struct FPathFinderRouteMaintenanceActionSnapshot
{
	FString SegmentId = TEXT("none");
	FString StartNodeId = TEXT("none");
	FString EndNodeId = TEXT("none");
	FString NodeId = TEXT("none");
	FString ArrivingSegmentId = TEXT("none");
	FString LeavingSegmentId = TEXT("none");
	float SegmentLength = 0.0f;
	float MinimumLength = 0.0f;
	float MaximumLength = 0.0f;
	float RequestDistanceAlongSpline = -1.0f;
	bool bSegmentWasJunction = false;
};

class PATHFINDER_API FPathFinderRouteMaintenanceDiagnostics
{
public:
	static void BeginHoverCapture();
	static uint64 GetHoverCaptureGeneration();
	static FString GetHoverLogPath();
	static void RecordClickLine(const FString& Line);
	static void RecordActionStart(const TCHAR* Mode, const FString& ActionId);
	/** Captures the selected route and merge-node metadata before an action can destroy it. */
	static FPathFinderRouteMaintenanceActionSnapshot CaptureActionSnapshot(
		const AFGVehiclePathSegment* Segment,
		const AFGVehiclePathNode* Node = nullptr,
		float RequestDistanceAlongSpline = -1.0f);
	/** Formats only immutable action metadata; exposed for focused automation coverage. */
	static FString FormatActionSnapshot(const FPathFinderRouteMaintenanceActionSnapshot& Snapshot);
	static void RecordActionResult(
		const TCHAR* Mode,
		const FString& ActionId,
		const TCHAR* ValidationPhase,
		const FPathFinderRouteMaintenanceResult& Result,
		const FPathFinderRouteMaintenanceActionSnapshot& Snapshot);

	/** Parses the bounded fixture schema without requiring a game world. */
	static bool TryLoadMinimizeFixture(const FString& Json, FPathFinderMinimizeDiagnosticFixture& OutFixture, FString& OutFailureReason);
	/** Loads an explicitly selected, bounded runtime capture from disk. */
	static bool TryLoadMinimizeFixtureFile(const FString& AbsolutePath, FPathFinderMinimizeDiagnosticFixture& OutFixture, FString& OutFailureReason);
	/** Validates a complete replay fixture before atomically replacing the selected capture file. */
	static bool TryStoreReplayableFixture(const FString& Json, const FString& AbsolutePath, FString& OutFailureReason);
	/** Replays geometry contact and geometry-preserving partition planning against a parsed capture; never mutates route geometry. */
	static bool ReplayMinimizeFixture(const FPathFinderMinimizeDiagnosticFixture& Fixture, FPathFinderMinimizeDiagnosticReplay& OutReplay);
	static FString BuildBuiltinMinimizeFixtureJson();
};
