#pragma once

#include "Components/SplineComponent.h"
#include "CoreMinimal.h"

class AFGVehiclePathNode;
class AFGVehiclePathSegment;
class UClass;

/** Runtime limits read from the effective vehicle-path hologram CDO. */
struct FPathFinderRouteLengthLimits
{
	float MinimumLength = 0.0f;
	float MaximumLength = 0.0f;

	bool IsValid() const;
};

/** A finite world-space point on a path spline, retained with its distance along that spline. */
struct FPathFinderMinimizeSplineSample
{
	FVector Location = FVector::ZeroVector;
	float DistanceAlongSpline = 0.0f;
};

/** A closed, conservative contact span measured on the selected source spline. */
struct FPathFinderMinimizeContactInterval
{
	float StartDistance = 0.0f;
	float EndDistance = 0.0f;
};

/** Distinguishes preflight rejection from a native mutation that could not be committed cleanly. */
enum class EPathFinderRouteMaintenanceOutcome : uint8
{
	RejectedPreflight,
	Applied,
	NativePartialFailure
};

/** Short, player-facing outcome used by the control tool while the detailed reason remains diagnostic-only. */
enum class EPathFinderRouteMaintenanceStatus : uint8
{
	Rejected,
	Updated,
	SegmentTooShort,
	SegmentTooLong,
	RouteOccupied,
	CannotMinimize,
	AlreadyMinimal,
	CheckRoute,
	NoUsableBlueConnection,
	NeighborAtLengthLimit,
	OverlapCoversRoute,
	NoSafeShortening,
	UnsupportedOverlappingSection,
	SplitUpdated,
	MergeUpdated,
	MinimizeUpdated,
	MendRevalidationQueued,
	MendStraightenedAndQueued,
	RouteOccupiedAfterPartialMinimize,
	MendGradeMismatchRevalidationQueued
};

/** A successful result is fully applied. NativePartialFailure always includes an operator-facing recovery warning. */
struct FPathFinderRouteMaintenanceResult
{
	EPathFinderRouteMaintenanceOutcome Outcome = EPathFinderRouteMaintenanceOutcome::RejectedPreflight;
	EPathFinderRouteMaintenanceStatus Status = EPathFinderRouteMaintenanceStatus::Rejected;
	bool bSucceeded = false;
	FString FailureReason;
	/** Optional action-bound diagnostics. These values do not affect route mutation or player-facing status. */
	FString DiagnosticPhase;
	/** Bounded operation-local predicate and identity detail for the correlated diagnostics log. */
	FString DiagnosticDetails;
	float DiagnosticGreenLength = 0.0f;
	float DiagnosticOverlapStart = 0.0f;
	float DiagnosticOverlapEnd = 0.0f;
	float DiagnosticStartCapacity = 0.0f;
	float DiagnosticEndCapacity = 0.0f;
	AFGVehiclePathNode* CreatedNode = nullptr;
	AFGVehiclePathSegment* ReplacementSegment = nullptr;
};

/**
 * Native vehicle-path maintenance with a strict server-side split transaction.
 *
 * Callers must supply the effective hologram class for the selected path buildable.
 * Its CDO is the authoritative source of the min/max segment lengths, including
 * any Blueprint default overrides.
 */
/** Identifies one external actor-owned path block without imposing source-block partitioning. */
struct FPathFinderExternalBlockCoverage
{
	const void* ActorIdentity = nullptr;
	int32 PathBlockIndex = INDEX_NONE;

	bool operator==(const FPathFinderExternalBlockCoverage& Other) const
	{
		return ActorIdentity == Other.ActorIdentity && PathBlockIndex == Other.PathBlockIndex;
	}
};

FORCEINLINE uint32 GetTypeHash(const FPathFinderExternalBlockCoverage& Coverage)
{
	return HashCombine(GetTypeHash(Coverage.ActorIdentity), GetTypeHash(Coverage.PathBlockIndex));
}

class PATHFINDER_API FPathFinderRouteMaintenance
{
public:
	/** Resolves the selected segment's configured hologram class without an asset-path assumption. */
	static UClass* ResolveEffectiveHologramClass(const AFGVehiclePathSegment* Segment);

	/** Cheap geometry-only preview. It deliberately does not inspect vehicle or reservation state. */
	static FPathFinderRouteMaintenanceResult QuerySplitGeometry(
		const AFGVehiclePathSegment* Segment,
		float SplitDistanceAlongSpline,
		UClass* EffectiveHologramClass);

	/** Cheap geometry-only merge preview for a directed one-in/one-out connecting node. */
	static FPathFinderRouteMaintenanceResult QueryMerge(
		const AFGVehiclePathNode* ConnectingNode,
		UClass* EffectiveHologramClass);

	/**
	 * Server-only split. Revalidates geometry, vehicle occupancy, and every path block
	 * immediately before calling the native split operation. Junction splits also validate external
	 * counterpart topology and spline geometry before committing.
	 */
	static FPathFinderRouteMaintenanceResult ExecuteSplitServer(
		AFGVehiclePathSegment* Segment,
		float SplitDistanceAlongSpline,
		UClass* EffectiveHologramClass);

	/** Server-only merge. The replacement is constructed and length-validated before either old segment is destroyed. */
	static FPathFinderRouteMaintenanceResult ExecuteMergeServer(
		AFGVehiclePathNode* ConnectingNode,
		UClass* EffectiveHologramClass);

	/** Server-only local tangent repair; native path validation is queued around the edited section. */
	static FPathFinderRouteMaintenanceResult MendPathSection(
		AFGVehiclePathSegment* Segment,
		float AimDistanceAlongSpline);

	/** Pure identity predicate used when collecting external counterparts while a replacement is staged. */
	static bool IsMergeExternalCounterpartIdentity(
		const void* CandidateIdentity,
		const void* FirstSegmentIdentity,
		const void* SecondSegmentIdentity,
		const void* SegmentIdentityToIgnore,
		const TSet<const void*>& AdditionalActorIdentitiesToIgnore);

	/** Pure subset check for external actor-and-path-block coverage after merge staging. */
	static bool DoesExternalBlockCoverageContain(
		const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
		const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage);

	/** Pure actor-identity guard paired with coverage containment to reject newly introduced counterparts. */
	static bool DoesExternalBlockCoverageUseOnlyExpectedActors(
		const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
		const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage);

	/** Pure actor-identity guard that ignores the two originals while their replacement is staged. */
	static bool DoesExternalBlockCoverageUseOnlyExpectedActors(
		const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
		const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage,
		const TSet<const void*>& IgnoredActorIdentities);

	/** Validate the junction flag while the original segments still overlap the replacement. */
	static bool DoesStagedMergeJunctionMatch(bool bExpectedExternalJunction, bool bActualJunction,
		const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage, const TSet<const void*>& OriginalActorIdentities);

	/** Cheap candidate check for shortening an overlapping junction by whole native path blocks. */
	static FPathFinderRouteMaintenanceResult QueryMinimizeGeometry(
		const AFGVehiclePathSegment* Segment,
		UClass* EffectiveHologramClass = nullptr);

	/** Server-only whole-block minimization. Revalidates traffic, reservations and overlap counterparts before commit. */
	static FPathFinderRouteMaintenanceResult ExecuteMinimizeServer(
		AFGVehiclePathSegment* Segment,
		UClass* EffectiveHologramClass = nullptr);


	/** Exposed for focused automation coverage of the boundary rules. */
	static bool AreSplitChildLengthsWithinLimits(
		float FirstChildLength,
		float SecondChildLength,
		const FPathFinderRouteLengthLimits& Limits);

	/** Plans bounded source-curve cut offsets for the union of all conservative contact spans. */
	static bool PlanMinimizePartitionCuts(
		float GreenLength,
		const TArray<FPathFinderMinimizeContactInterval>& ContactIntervals,
		const FPathFinderRouteLengthLimits& Limits,
		TArray<float>& OutSplitDistances);

	/** Compatibility wrapper for callers that still supply one contact span. */
	static bool PlanMinimizePartitionCuts(
		float GreenLength,
		float OverlapStart,
		float OverlapEnd,
		const FPathFinderRouteLengthLimits& Limits,
		TArray<float>& OutSplitDistances);

	/**
	 * Computes sorted, disjoint conservative green-spline contact spans across all external paths.
	 * Samples represent their source spline in world space; vehicle extents are the native
	 * CalculateLargestAllowedVehicleExtents values, not the aiming collision extent.
	 */
	static bool FindMinimizeGeometryContactIntervals(
		const TArray<FPathFinderMinimizeSplineSample>& GreenSamples,
		const TArray<TArray<FPathFinderMinimizeSplineSample>>& CounterpartSamples,
		const FVector& GreenVehicleExtents,
		const TArray<FVector>& CounterpartVehicleExtents,
		float GreenOverlapVehicleSpacing,
		const TArray<float>& CounterpartOverlapVehicleSpacings,
		TArray<FPathFinderMinimizeContactInterval>& OutIntervals);

	/** Compatibility wrapper that returns the legacy envelope for replay and legacy callers. */
	static bool FindMinimizeGeometryContactInterval(
		const TArray<FPathFinderMinimizeSplineSample>& GreenSamples,
		const TArray<TArray<FPathFinderMinimizeSplineSample>>& CounterpartSamples,
		const FVector& GreenVehicleExtents,
		const TArray<FVector>& CounterpartVehicleExtents,
		float GreenOverlapVehicleSpacing,
		const TArray<float>& CounterpartOverlapVehicleSpacings,
		float& OutStartDistance,
		float& OutEndDistance);

	/** Concatenates two world-space segment point sets into one replacement actor's local space. */
	static bool ConcatenateSplinePointData(
		const TArray<FSplinePointData>& FirstWorldPoints,
		const TArray<FSplinePointData>& SecondWorldPoints,
		const FTransform& TargetTransform,
		TArray<FSplinePointData>& OutSplinePoints);

	/** Bounded world-space geometry validation for split children. It samples every source and child spline span at normalized arc-length positions with a 2 cm tolerance, so it accepts equivalent native point layouts while conservatively rejecting unchecked or deformed geometry. This is tolerance-bounded validation, not algebraic equality. */
	static bool DoesSplitSplineGeometryPreserveOriginal(
		const TArray<FSplinePointData>& OriginalLocalPoints,
		const FTransform& OriginalTransform,
		float SplitInputKey,
		const TArray<FSplinePointData>& FirstChildWorldPoints,
		const TArray<FSplinePointData>& SecondChildWorldPoints);

private:
	static bool TryGetEffectiveLengthLimits(
		UClass* EffectiveHologramClass,
		FPathFinderRouteLengthLimits& OutLimits,
		FString& OutFailureReason);
};
