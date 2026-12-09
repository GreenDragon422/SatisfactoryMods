#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "PathFinderRouteMaintenance.h"
#include "Components/SplineComponent.h"
#include "UObject/UObjectGlobals.h"

#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceChildLengthLimitsTest,
	"PathFinder.RouteMaintenance.ChildLengthLimits",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceChildLengthLimitsTest::RunTest(const FString& Parameters)
{
	const FPathFinderRouteLengthLimits Limits{100.0f, 10000.0f};
	const FPathFinderRouteMaintenanceResult FreshResult;
	TestTrue(
		TEXT("A default result is an unchanged preflight rejection"),
		FreshResult.Outcome == EPathFinderRouteMaintenanceOutcome::RejectedPreflight && !FreshResult.bSucceeded);
	TestNull(
		TEXT("A null segment resolves no hologram class"),
		FPathFinderRouteMaintenance::ResolveEffectiveHologramClass(nullptr));

	TestTrue(
		TEXT("Both child lengths inside the effective limits are accepted"),
		FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(100.0f, 10000.0f, Limits));
	TestFalse(
		TEXT("A child shorter than the effective minimum is rejected"),
		FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(99.0f, 500.0f, Limits));
	TestFalse(
		TEXT("A child longer than the effective maximum is rejected"),
		FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(500.0f, 10001.0f, Limits));
	TestFalse(
		TEXT("A NaN child length is rejected"),
		FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(std::numeric_limits<float>::quiet_NaN(), 500.0f, Limits));
	TestFalse(
		TEXT("Invalid effective limits are rejected"),
		FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(
			500.0f,
			500.0f,
			FPathFinderRouteLengthLimits{1000.0f, 100.0f}));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceConcatenatesSplineGeometryTest,
	"PathFinder.RouteMaintenance.ConcatenatesSplineGeometry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceConcatenatesSplineGeometryTest::RunTest(const FString& Parameters)
{
	TArray<FSplinePointData> FirstPoints;
	FirstPoints.Emplace(FVector(100.0f, 0.0f, 0.0f), FVector(-1.0f, 0.0f, 0.0f), FVector(2.0f, 0.0f, 0.0f));
	FirstPoints.Emplace(FVector(200.0f, 0.0f, 0.0f), FVector(3.0f, 0.0f, 0.0f), FVector(4.0f, 0.0f, 0.0f));

	TArray<FSplinePointData> SecondPoints;
	SecondPoints.Emplace(FVector(200.0f, 0.0f, 0.0f), FVector(5.0f, 0.0f, 0.0f), FVector(6.0f, 0.0f, 0.0f));
	SecondPoints.Emplace(FVector(300.0f, 0.0f, 0.0f), FVector(7.0f, 0.0f, 0.0f), FVector(8.0f, 0.0f, 0.0f));

	TArray<FSplinePointData> MergedPoints;
	const bool bMerged = FPathFinderRouteMaintenance::ConcatenateSplinePointData(
		FirstPoints,
		SecondPoints,
		FTransform(FVector(100.0f, 0.0f, 0.0f)),
		MergedPoints);

	TestTrue(TEXT("Connected segment point data is concatenated"), bMerged);
	TestEqual(TEXT("The shared node is represented once"), MergedPoints.Num(), 3);
	TestEqual(TEXT("The first point is transformed into the replacement's local space"), MergedPoints[0].Location, FVector::ZeroVector);
	TestEqual(TEXT("The final point preserves its local endpoint"), MergedPoints[2].Location, FVector(200.0f, 0.0f, 0.0f));
	TestEqual(TEXT("The shared point preserves the arriving tangent from the first segment"), MergedPoints[1].ArriveTangent, FVector(3.0f, 0.0f, 0.0f));
	TestEqual(TEXT("The shared point preserves the leaving tangent from the second segment"), MergedPoints[1].LeaveTangent, FVector(6.0f, 0.0f, 0.0f));

	SecondPoints[0].Location.X += 2.0f;
	TestFalse(
		TEXT("Mismatched endpoints are rejected before a replacement can be constructed"),
		FPathFinderRouteMaintenance::ConcatenateSplinePointData(
			FirstPoints,
			SecondPoints,
			FTransform::Identity,
			MergedPoints));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceSplitSplineGeometryTest,
	"PathFinder.RouteMaintenance.SplitSplineGeometry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceSplitSplineGeometryTest::RunTest(const FString& Parameters)
{
	auto TransformToWorld = [](const TArray<FSplinePointData>& LocalPoints, const FTransform& Transform)
	{
		TArray<FSplinePointData> WorldPoints;
		WorldPoints.Reserve(LocalPoints.Num());
		for (const FSplinePointData& LocalPoint : LocalPoints)
		{
			WorldPoints.Emplace(
				Transform.TransformPosition(LocalPoint.Location),
				Transform.TransformVectorNoScale(LocalPoint.ArriveTangent),
				Transform.TransformVectorNoScale(LocalPoint.LeaveTangent));
		}
		return WorldPoints;
	};

	auto BuildExpectedTwoPointChildren = [](const TArray<FSplinePointData>& WorldPoints, const float SplitInputKey, TArray<FSplinePointData>& OutFirst, TArray<FSplinePointData>& OutSecond)
	{
		const FSplinePointData& Start = WorldPoints[0];
		const FSplinePointData& End = WorldPoints[1];
		const FVector SplitLocation = FMath::CubicInterp(Start.Location, Start.LeaveTangent, End.Location, End.ArriveTangent, SplitInputKey);
		const FVector SplitTangent = FMath::CubicInterpDerivative(Start.Location, Start.LeaveTangent, End.Location, End.ArriveTangent, SplitInputKey);
		OutFirst = {FSplinePointData(Start.Location, Start.ArriveTangent, Start.LeaveTangent * SplitInputKey), FSplinePointData(SplitLocation, SplitTangent * SplitInputKey, FVector::ZeroVector)};
		OutSecond = {FSplinePointData(SplitLocation, FVector::ZeroVector, SplitTangent * (1.0f - SplitInputKey)), FSplinePointData(End.Location, End.ArriveTangent * (1.0f - SplitInputKey), End.LeaveTangent)};
	};

	const float SplitInputKey = 0.5f;
	TArray<FSplinePointData> BentLocalPoints;
	BentLocalPoints.Emplace(FVector::ZeroVector, FVector::ZeroVector, FVector(240.0f, 300.0f, 0.0f));
	BentLocalPoints.Emplace(FVector(500.0f, 0.0f, 0.0f), FVector(220.0f, -260.0f, 0.0f), FVector::ZeroVector);
	const FTransform BentTransform(FRotator(0.0f, 90.0f, 0.0f), FVector(400.0f, -125.0f, 0.0f));
	const TArray<FSplinePointData> BentWorldPoints = TransformToWorld(BentLocalPoints, BentTransform);
	TArray<FSplinePointData> BentFirstChild;
	TArray<FSplinePointData> BentSecondChild;
	BuildExpectedTwoPointChildren(BentWorldPoints, SplitInputKey, BentFirstChild, BentSecondChild);
	TestTrue(
		TEXT("A curved source spline preserves its shape across split control data and distinct local origins"),
		FPathFinderRouteMaintenance::DoesSplitSplineGeometryPreserveOriginal(
			BentLocalPoints,
			BentTransform,
			SplitInputKey,
			BentFirstChild,
			BentSecondChild));

	TArray<FSplinePointData> BentFirstGrandchild;
	TArray<FSplinePointData> BentMiddleChild;
	BuildExpectedTwoPointChildren(BentFirstChild, SplitInputKey, BentFirstGrandchild, BentMiddleChild);
	TArray<FSplinePointData> BentFirstChildWithExtraControlPoint = BentFirstGrandchild;
	BentFirstChildWithExtraControlPoint.Last().LeaveTangent = BentMiddleChild[0].LeaveTangent;
	BentFirstChildWithExtraControlPoint.Add(BentMiddleChild[1]);
	TestTrue(
		TEXT("An equivalent curved child with an extra split control point is accepted"),
		FPathFinderRouteMaintenance::DoesSplitSplineGeometryPreserveOriginal(
			BentLocalPoints,
			BentTransform,
			SplitInputKey,
			BentFirstChildWithExtraControlPoint,
			BentSecondChild));

	TArray<FSplinePointData> StraightLocalPoints;
	StraightLocalPoints.Emplace(FVector::ZeroVector, FVector::ZeroVector, FVector(1000.0f, 0.0f, 0.0f));
	StraightLocalPoints.Emplace(FVector(1000.0f, 0.0f, 0.0f), FVector(1000.0f, 0.0f, 0.0f), FVector::ZeroVector);
	const TArray<FSplinePointData> StraightWorldPoints = TransformToWorld(StraightLocalPoints, FTransform::Identity);
	TArray<FSplinePointData> StraightFirstChild;
	TArray<FSplinePointData> StraightSecondChild;
	BuildExpectedTwoPointChildren(StraightWorldPoints, SplitInputKey, StraightFirstChild, StraightSecondChild);
	TestTrue(
		TEXT("A straight source spline preserves its native split children"),
		FPathFinderRouteMaintenance::DoesSplitSplineGeometryPreserveOriginal(
			StraightLocalPoints,
			FTransform::Identity,
			SplitInputKey,
			StraightFirstChild,
			StraightSecondChild));

	TArray<FSplinePointData> WrongInteriorFirstChild = BentFirstChild;
	const FVector FirstChildChordDirection = (WrongInteriorFirstChild.Last().Location - WrongInteriorFirstChild[0].Location).GetSafeNormal();
	auto ReflectAcrossFirstChildChord = [&FirstChildChordDirection](const FVector& Tangent)
	{
		return 2.0f * FVector::DotProduct(Tangent, FirstChildChordDirection) * FirstChildChordDirection - Tangent;
	};
	WrongInteriorFirstChild[0].LeaveTangent = ReflectAcrossFirstChildChord(WrongInteriorFirstChild[0].LeaveTangent);
	WrongInteriorFirstChild[1].ArriveTangent = ReflectAcrossFirstChildChord(WrongInteriorFirstChild[1].ArriveTangent);
	TestEqual(TEXT("The malformed child keeps the original outer start"), WrongInteriorFirstChild[0].Location, BentWorldPoints[0].Location);
	TestEqual(TEXT("The malformed child keeps the native junction position"), WrongInteriorFirstChild.Last().Location, BentSecondChild[0].Location);
	TestFalse(
		TEXT("A reflected child with the same endpoints and length but a changed cubic interior is rejected"),
		FPathFinderRouteMaintenance::DoesSplitSplineGeometryPreserveOriginal(
			BentLocalPoints,
			BentTransform,
			SplitInputKey,
			WrongInteriorFirstChild,
			BentSecondChild));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceMinimizePartitionPlannerTest,
	"PathFinder.RouteMaintenance.MinimizePartitionPlanner",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceMinimizePartitionPlannerTest::RunTest(const FString& Parameters)
{
	const FPathFinderRouteLengthLimits Limits{ 100.0f, 1000.0f };
	TArray<float> Cuts;
	TestTrue(TEXT("Interior overlap is isolated by two native cuts"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 300.0f, 700.0f, Limits, Cuts));
	TestEqual(TEXT("Interior overlap plans two cuts"), Cuts.Num(), 2);
	TestEqual(TEXT("Interior first child retains its original start extent"), Cuts[0], 300.0f);
	TestEqual(TEXT("Interior second cut remains in original spline-distance coordinates"), Cuts[1], 700.0f);
	TestEqual(TEXT("Two-cut plan conserves complete original path length"), Cuts[0] + (Cuts[1] - Cuts[0]) + (1000.0f - Cuts[1]), 1000.0f);

	TestTrue(TEXT("Start-edge overlap uses one legal boundary cut"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 0.0f, 400.0f, Limits, Cuts));
	TestEqual(TEXT("Start-edge cut preserves the full overlap section"), Cuts[0], 400.0f);
	TestTrue(TEXT("End-edge overlap uses one legal boundary cut"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 600.0f, 1000.0f, Limits, Cuts));
	TestEqual(TEXT("End-edge cut preserves the full clear prefix"), Cuts[0], 600.0f);

	TestTrue(TEXT("A short interior overlap still keeps one valid non-overlap boundary"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 300.0f, 350.0f, Limits, Cuts));
	TestEqual(TEXT("Short interior overlap declines only the unsafe second cut"), Cuts.Num(), 1);
	TestEqual(TEXT("Short interior cut keeps the original start boundary"), Cuts[0], 300.0f);
	TestFalse(TEXT("Full-route overlap has no geometry-preserving cut"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 0.0f, 1000.0f, Limits, Cuts));
	TestEqual(TEXT("Rejected full-route overlap leaves no stale cut"), Cuts.Num(), 0);
	TestFalse(TEXT("A zero-width contact does not create a gratuitous split"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 500.0f, 500.0f, Limits, Cuts));
	TestEqual(TEXT("Rejected zero-width contact leaves no stale cut"), Cuts.Num(), 0);
	TestFalse(TEXT("A cut that would create a sub-minimum child is declined"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, 50.0f, 950.0f, Limits, Cuts));
	const TArray<FPathFinderMinimizeContactInterval> DisjointIntervals{
		{ 200.0f, 300.0f }, { 500.0f, 600.0f } };
	TestTrue(TEXT("Two disjoint overlaps preserve their legal interior clear gap"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, DisjointIntervals, Limits, Cuts));
	TestEqual(TEXT("Disjoint overlaps plan every legal source-distance boundary"), Cuts.Num(), 4);
	TestEqual(TEXT("Later cuts retain original source offsets"), Cuts[2], 500.0f);
	TestEqual(TEXT("All planned spans conserve the original route"), Cuts[0] + (Cuts[1] - Cuts[0]) + (Cuts[2] - Cuts[1]) + (Cuts[3] - Cuts[2]) + (1000.0f - Cuts[3]), 1000.0f);
	TestTrue(TEXT("Touching or duplicate intervals union before planning"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f,
			{ { 600.0f, 700.0f }, { 200.0f, 300.0f }, { 300.0f, 400.0f }, { 200.0f, 300.0f } }, Limits, Cuts));
	TArray<FPathFinderMinimizeContactInterval> OverBudgetIntervals;
	OverBudgetIntervals.SetNum(65);
	TestFalse(TEXT("Planner contact interval cap rejects before any cut is emitted"),
		FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(1000.0f, OverBudgetIntervals, Limits, Cuts));
	TestTrue(TEXT("Planner cap rejection leaves no stale cut"), Cuts.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceMinimizeGeometryContactTest,
	"PathFinder.RouteMaintenance.MinimizeGeometryContact",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceMinimizeGeometryContactTest::RunTest(const FString& Parameters)
{
	auto MakeSamples = [](const TArray<FVector>& Points)
	{
		TArray<FPathFinderMinimizeSplineSample> Samples;
		float Distance = 0.0f;
		for (int32 Index = 0; Index < Points.Num(); ++Index)
		{
			if (Index > 0) { Distance += FVector::Distance(Points[Index - 1], Points[Index]); }
			Samples.Add({ Points[Index], Distance });
		}
		return Samples;
	};
	const TArray<FPathFinderMinimizeSplineSample> Green = MakeSamples({
		FVector(0.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector(200.0f, 0.0f, 0.0f),
		FVector(300.0f, 0.0f, 0.0f), FVector(400.0f, 0.0f, 0.0f), FVector(500.0f, 0.0f, 0.0f),
		FVector(600.0f, 0.0f, 0.0f), FVector(700.0f, 0.0f, 0.0f), FVector(800.0f, 0.0f, 0.0f),
		FVector(900.0f, 0.0f, 0.0f), FVector(1000.0f, 0.0f, 0.0f) });
	float Start = 0.0f;
	float End = 0.0f;
	const FVector Extents(25.0f, 25.0f, 25.0f);

	TestTrue(TEXT("Perpendicular crossing retains a finite interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(500.0f, -200.0f, 0.0f), FVector(500.0f, 200.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Perpendicular interval encloses the crossing"), Start <= 500.0f && End >= 500.0f);
	TestTrue(TEXT("Perpendicular crossing retains only the contacted chord portion"), Start > 400.0f && End < 600.0f);
	TestTrue(TEXT("Oblique nearby path retains a finite interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(300.0f, -200.0f, 0.0f), FVector(700.0f, 200.0f, 0.0f) }) },
			Extents, { Extents }, 15.0f, { 15.0f }, Start, End));
	TestTrue(TEXT("Parallel nearby path retains a finite interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(200.0f, 40.0f, 0.0f), FVector(800.0f, 40.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Parallel contact remains bounded to its covered route span"), Start > 100.0f && End < 900.0f);
	TArray<FPathFinderMinimizeContactInterval> HalfLoopContactIntervals;
	TestTrue(TEXT("One half-loop counterpart can contribute two separate contacts"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
			Green, { MakeSamples({ FVector(100.0f, -100.0f, 0.0f), FVector(100.0f, 100.0f, 0.0f), FVector(900.0f, 100.0f, 0.0f), FVector(900.0f, -100.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, HalfLoopContactIntervals));
	TestEqual(TEXT("Half-loop retains both crossing spans instead of their envelope"), HalfLoopContactIntervals.Num(), 2);
	TArray<FPathFinderMinimizeContactInterval> DisjointContactIntervals;
	TestTrue(TEXT("Disjoint contacts remain separate geometry intervals"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
			Green, { MakeSamples({ FVector(100.0f, -100.0f, 0.0f), FVector(100.0f, 100.0f, 0.0f) }),
				MakeSamples({ FVector(900.0f, -100.0f, 0.0f), FVector(900.0f, 100.0f, 0.0f) }) },
			Extents, { Extents, Extents }, 0.0f, { 0.0f, 0.0f }, DisjointContactIntervals));
	TestEqual(TEXT("Two separated counterpart contacts retain two union intervals"), DisjointContactIntervals.Num(), 2);
	TestTrue(TEXT("The clear middle gap is retained between disjoint contacts"), DisjointContactIntervals[0].EndDistance < DisjointContactIntervals[1].StartDistance);
	TArray<FPathFinderMinimizeContactInterval> TouchingContactIntervals;
	TestTrue(TEXT("Overlapping ranges from separate counterparts union conservatively"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
			Green, { MakeSamples({ FVector(500.0f, -100.0f, 0.0f), FVector(500.0f, 100.0f, 0.0f) }),
				MakeSamples({ FVector(520.0f, -100.0f, 0.0f), FVector(520.0f, 100.0f, 0.0f) }) },
			Extents, { Extents, Extents }, 0.0f, { 0.0f, 0.0f }, TouchingContactIntervals));
	TestEqual(TEXT("Overlapping counterpart ranges produce one union interval"), TouchingContactIntervals.Num(), 1);
	TestFalse(TEXT("Different-height paths outside both footprints do not contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(200.0f, 0.0f, 1000.0f), FVector(800.0f, 0.0f, 1000.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	TArray<FPathFinderMinimizeSplineSample> NonFinite = Green;
	NonFinite[1].DistanceAlongSpline = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("Non-finite sample distances are rejected"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			NonFinite, { MakeSamples({ FVector(500.0f, -100.0f, 0.0f), FVector(500.0f, 100.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	float BaselineStart = 0.0f;
	float BaselineEnd = 0.0f;
	TestTrue(TEXT("Baseline contact interval is finite for spacing isolation"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(500.0f, -200.0f, 0.0f), FVector(500.0f, 200.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, BaselineStart, BaselineEnd));
	TestTrue(TEXT("A far counterpart with different spacing does not alter the original contact interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green,
			{ MakeSamples({ FVector(500.0f, -200.0f, 0.0f), FVector(500.0f, 200.0f, 0.0f) }),
				MakeSamples({ FVector(500.0f, 100000.0f, 0.0f), FVector(500.0f, 100200.0f, 0.0f) }) },
			Extents, { Extents, Extents }, 0.0f, { 0.0f, 10000.0f }, Start, End)
		&& FMath::IsNearlyEqual(Start, BaselineStart) && FMath::IsNearlyEqual(End, BaselineEnd));
	TestFalse(TEXT("Non-finite counterpart spacing is rejected"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(500.0f, -100.0f, 0.0f), FVector(500.0f, 100.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { std::numeric_limits<float>::quiet_NaN() }, Start, End));
	TArray<TArray<FPathFinderMinimizeSplineSample>> Counterparts32;
	Counterparts32.Init(MakeSamples({ FVector(500.0f, -100.0f, 0.0f), FVector(500.0f, 100.0f, 0.0f) }), 32);
	TArray<FVector> CounterpartExtents32;
	CounterpartExtents32.Init(Extents, 32);
	TArray<float> CounterpartSpacings32;
	CounterpartSpacings32.Init(0.0f, 32);
	TestTrue(TEXT("Thirty-two valid counterparts fit the geometry work budget"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, Counterparts32, Extents, CounterpartExtents32, 0.0f, CounterpartSpacings32, Start, End));
	TArray<TArray<FPathFinderMinimizeSplineSample>> Counterparts33 = Counterparts32;
	Counterparts33.Add(MakeSamples({ FVector(500.0f, -100.0f, 0.0f), FVector(500.0f, 100.0f, 0.0f) }));
	TArray<FVector> CounterpartExtents33 = CounterpartExtents32;
	CounterpartExtents33.Add(Extents);
	TArray<float> CounterpartSpacings33 = CounterpartSpacings32;
	CounterpartSpacings33.Add(0.0f);
	TestFalse(TEXT("Thirty-three valid counterparts exceed the geometry work budget"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, Counterparts33, Extents, CounterpartExtents33, 0.0f, CounterpartSpacings33, Start, End));
	TestTrue(TEXT("Curved sample path and anisotropic extents retain represented contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(350.0f, -200.0f, 0.0f), FVector(500.0f, 0.0f, 0.0f), FVector(650.0f, 200.0f, 0.0f) }) },
			FVector(50.0f, 20.0f, 10.0f), { FVector(100.0f, 10.0f, 5.0f) }, 0.0f, { 0.0f }, Start, End)
		&& Start <= 500.0f && End >= 500.0f);
	const FVector LongNarrowExtents(200.0f, 25.0f, 25.0f);
	TestTrue(TEXT("Perpendicular long-narrow footprints retain only a middle interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(500.0f, -200.0f, 0.0f), FVector(500.0f, 200.0f, 0.0f) }) },
			LongNarrowExtents, { LongNarrowExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Perpendicular long-narrow interval is shorter than the full green route"), Start > 0.0f && End < 1000.0f);
	const FVector ObliqueExtents(50.0f, 20.0f, 20.0f);
	TestTrue(TEXT("Oblique anisotropic footprints retain only a middle interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(450.0f, -120.0f, 0.0f), FVector(550.0f, 120.0f, 0.0f) }) },
			ObliqueExtents, { ObliqueExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Oblique anisotropic interval is shorter than the full green route"), Start > 0.0f && End < 1000.0f);
	TestFalse(TEXT("Parallel long-narrow routes separated laterally do not contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(0.0f, 300.0f, 0.0f), FVector(1000.0f, 300.0f, 0.0f) }) },
			LongNarrowExtents, { LongNarrowExtents }, 0.0f, { 0.0f }, Start, End));
	TestFalse(TEXT("Parallel long-narrow routes separated vertically do not contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(0.0f, 0.0f, 300.0f), FVector(1000.0f, 0.0f, 300.0f) }) },
			LongNarrowExtents, { LongNarrowExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Multiple directional crossings remain one enclosed interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green,
			{ MakeSamples({ FVector(200.0f, -100.0f, 0.0f), FVector(200.0f, 100.0f, 0.0f) }),
				MakeSamples({ FVector(800.0f, -100.0f, 0.0f), FVector(800.0f, 100.0f, 0.0f) }) },
			ObliqueExtents, { ObliqueExtents, ObliqueExtents }, 0.0f, { 0.0f, 0.0f }, Start, End));
	TestTrue(TEXT("Multiple directional crossings enclose both crossings without reaching green ends"),
		Start <= 200.0f && End >= 800.0f && Start > 0.0f && End < 1000.0f);
	const TArray<FPathFinderMinimizeSplineSample> CurvedGreen = MakeSamples({
		FVector(0.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f),
		FVector(100.0f, 100.0f, 0.0f), FVector(200.0f, 100.0f, 0.0f) });
	TestTrue(TEXT("Curved green samples retain a finite directional contact interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			CurvedGreen, { MakeSamples({ FVector(100.0f, 20.0f, 0.0f), FVector(100.0f, 80.0f, 0.0f) }) },
			ObliqueExtents, { ObliqueExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Curved green interval fits its sampled minimum and maximum distances"),
		Start >= CurvedGreen[0].DistanceAlongSpline && End <= CurvedGreen.Last().DistanceAlongSpline && End > Start);
	const TArray<FPathFinderMinimizeSplineSample> SaggingGreen = {
		{ FVector(0.0f, 0.0f, 0.0f), 0.0f },
		{ FVector(100.0f, 0.0f, 0.0f), 140.0f },
		{ FVector(200.0f, 0.0f, 0.0f), 280.0f }
	};
	const FVector SagExtents(25.0f, 25.0f, 25.0f);
	TestTrue(TEXT("Sagging samples retain arc distance beyond each chord"),
		SaggingGreen[1].DistanceAlongSpline - SaggingGreen[0].DistanceAlongSpline
			> FVector::Distance(SaggingGreen[0].Location, SaggingGreen[1].Location));
	TestFalse(TEXT("The equivalent chord-only samples do not reach the elevated counterpart"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			MakeSamples({ FVector(0.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector(200.0f, 0.0f, 0.0f) }),
			{ MakeSamples({ FVector(0.0f, 90.0f, 0.0f), FVector(200.0f, 90.0f, 0.0f) }) },
			SagExtents, { SagExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Sag padding retains the elevated counterpart contact interval"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			SaggingGreen,
			{ MakeSamples({ FVector(0.0f, 90.0f, 0.0f), FVector(200.0f, 90.0f, 0.0f) }) },
			SagExtents, { SagExtents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Sag-padded contact is finite and bounded by its represented arc"),
		FMath::IsFinite(Start) && FMath::IsFinite(End) && Start >= 0.0f && End <= 280.0f
			&& FMath::IsNearlyEqual(Start, 0.0f) && FMath::IsNearlyEqual(End, 280.0f));
	// The SAT broad phase intentionally allows only KINDA_SMALL_NUMBER numerical touching; this skew is materially outside both lateral footprints.
	TestFalse(TEXT("Near-parallel skew outside the SAT touch tolerance does not contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(0.0f, 50.1f, 0.0f), FVector(1000.0f, 50.3f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Endpoint tangency remains a conservative zero-width SAT contact"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Green, { MakeSamples({ FVector(1050.0f, -100.0f, 0.0f), FVector(1050.0f, 100.0f, 0.0f) }) },
			Extents, { Extents }, 0.0f, { 0.0f }, Start, End));
	TestTrue(TEXT("Endpoint tangency reports a zero-width interval at the green endpoint"),
		FMath::IsNearlyEqual(Start, 1000.0f) && FMath::IsNearlyEqual(End, 1000.0f));
	TArray<FVector> DensePoints;
	for (int32 Index = 0; Index < 257; ++Index)
	{
		DensePoints.Add(FVector(static_cast<float>(Index) * 100.0f, 0.0f, 0.0f));
	}
	const TArray<FPathFinderMinimizeSplineSample> Dense = MakeSamples(DensePoints);
	TestFalse(TEXT("Aggregate segment comparison budget is rejected before nested comparisons"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
			Dense, { Dense, Dense }, Extents, { Extents, Extents }, 0.0f, { 0.0f, 0.0f }, Start, End));
	TArray<FVector> MultiContactPoints;
	for (int32 Index = 0; Index < 66; ++Index)
	{
		MultiContactPoints.Add(FVector(static_cast<float>(Index) * 10.0f, 0.0f, 0.0f));
	}
	const TArray<FPathFinderMinimizeSplineSample> MultiContactGreen = MakeSamples(MultiContactPoints);
	const TArray<FPathFinderMinimizeSplineSample> MultiContactCounterpart = MakeSamples(MultiContactPoints);
	const FVector BroadExtents(1000.0f, 1000.0f, 1000.0f);
	TArray<FPathFinderMinimizeContactInterval> MultiContactIntervals;
	TestTrue(TEXT("Thousands of valid SAT contacts fit the pair-work budget"),
		FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
			MultiContactGreen, { MultiContactCounterpart }, BroadExtents, { BroadExtents }, 0.0f, { 0.0f }, MultiContactIntervals));
	TestTrue(TEXT("Thousands of contacts union to one interval covering the full represented route"),
		MultiContactIntervals.Num() == 1
			&& FMath::IsNearlyEqual(MultiContactIntervals[0].StartDistance, 0.0f)
			&& FMath::IsNearlyEqual(MultiContactIntervals[0].EndDistance, 650.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceExternalBlockCoverageTest,
	"PathFinder.RouteMaintenance.ExternalBlockCoverage",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceExternalBlockCoverageTest::RunTest(const FString& Parameters)
{
	int32 SharedCounterpartIdentity = 0;
	int32 UnexpectedCounterpartIdentity = 0;
	int32 StagedFirstOriginalIdentity = 0;
	int32 StagedSecondOriginalIdentity = 0;
	const FPathFinderExternalBlockCoverage SharedBlockZero{ &SharedCounterpartIdentity, 0 };
	const FPathFinderExternalBlockCoverage SharedBlockOne{ &SharedCounterpartIdentity, 1 };
	const FPathFinderExternalBlockCoverage SharedBlockTwo{ &SharedCounterpartIdentity, 2 };
	const FPathFinderExternalBlockCoverage UnexpectedBlock{ &UnexpectedCounterpartIdentity, 0 };
	const FPathFinderExternalBlockCoverage StagedFirstOriginalBlock{ &StagedFirstOriginalIdentity, 0 };
	const FPathFinderExternalBlockCoverage StagedSecondOriginalBlock{ &StagedSecondOriginalIdentity, 0 };

	const TSet<FPathFinderExternalBlockCoverage> ExpectedCoverage{ SharedBlockZero, SharedBlockOne };
	const TSet<FPathFinderExternalBlockCoverage> SharedCounterpartUnion{ SharedBlockZero, SharedBlockOne };
	TestTrue(TEXT("A shared counterpart preserves both distinct external block indices"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(ExpectedCoverage, SharedCounterpartUnion));

	const TSet<FPathFinderExternalBlockCoverage> MissingOneSharedBlock{ SharedBlockZero };
	TestFalse(TEXT("Missing one shared-counterpart block index rejects the coverage"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(ExpectedCoverage, MissingOneSharedBlock));

	const TSet<FPathFinderExternalBlockCoverage> NativeExpandedCoverage{ SharedBlockZero, SharedBlockOne, SharedBlockTwo };
	TestTrue(TEXT("A native replacement may add another block on an existing counterpart"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(ExpectedCoverage, NativeExpandedCoverage));
	TestTrue(TEXT("The additional native block retains the expected actor identity"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(ExpectedCoverage, NativeExpandedCoverage));

	const int32 FirstCutSiblingIdentity = 0;
	const FPathFinderExternalBlockCoverage FirstCutSiblingBlock{ &FirstCutSiblingIdentity, 0 };
	const TSet<FPathFinderExternalBlockCoverage> SecondCutCoverageWithSibling{
		SharedBlockZero, SharedBlockOne, FirstCutSiblingBlock };
	TestTrue(TEXT("The second cut can retain the original external block coverage"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(ExpectedCoverage, SecondCutCoverageWithSibling));
	TestFalse(TEXT("The first-cut sibling is not an allowed external counterpart for the second cut"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(ExpectedCoverage, SecondCutCoverageWithSibling));

	const TSet<const void*> StagedOriginalActorIdentities{ &StagedFirstOriginalIdentity, &StagedSecondOriginalIdentity };
	const TSet<FPathFinderExternalBlockCoverage> ReplacementStagingCoverage{
		SharedBlockZero, SharedBlockOne, StagedFirstOriginalBlock, StagedSecondOriginalBlock };
	const TSet<FPathFinderExternalBlockCoverage> OriginalsOnlyCoverage{ StagedFirstOriginalBlock, StagedSecondOriginalBlock };
	const TSet<FPathFinderExternalBlockCoverage> EmptyCoverage;
	TestTrue(TEXT("Staged original references explain a temporary junction without external counterparts"),
		FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(false, true, OriginalsOnlyCoverage, StagedOriginalActorIdentities));
	TestFalse(TEXT("A junction without an external counterpart or staged original reference is rejected"),
		FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(false, true, EmptyCoverage, StagedOriginalActorIdentities));
	TestFalse(TEXT("A missing junction remains invalid when external counterparts exist"),
		FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(true, false, ReplacementStagingCoverage, StagedOriginalActorIdentities));
	TestTrue(TEXT("A missing external junction remains valid when staged originals temporarily overlap the replacement"),
		FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(false, false, OriginalsOnlyCoverage, StagedOriginalActorIdentities));
	TestTrue(TEXT("An external junction remains valid during staging"),
		FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(true, true, ReplacementStagingCoverage, StagedOriginalActorIdentities));
	TestTrue(TEXT("Staged originals do not count as new external actors"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(
			ExpectedCoverage, ReplacementStagingCoverage, StagedOriginalActorIdentities));

	const TSet<FPathFinderExternalBlockCoverage> UnexpectedActorCoverage{
		SharedBlockZero, SharedBlockOne, StagedFirstOriginalBlock, StagedSecondOriginalBlock, UnexpectedBlock };
	TestFalse(TEXT("An unexpected actor still fails when staged originals are ignored"),
		FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(
			ExpectedCoverage, UnexpectedActorCoverage, StagedOriginalActorIdentities));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceExternalCounterpartIdentityTest,
	"PathFinder.RouteMaintenance.ExternalCounterpartIdentity",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceExternalCounterpartIdentityTest::RunTest(const FString& Parameters)
{
	int32 ReplacementIdentity = 0;
	int32 FirstLiveOriginalIdentity = 0;
	int32 SecondLiveOriginalIdentity = 0;
	int32 UnrelatedCounterpartIdentity = 0;
	const TSet<const void*> StagedOriginalActorIdentities{ &FirstLiveOriginalIdentity, &SecondLiveOriginalIdentity };

	TestFalse(TEXT("A first live original is excluded from replacement counterpart collection"),
		FPathFinderRouteMaintenance::IsMergeExternalCounterpartIdentity(
			&FirstLiveOriginalIdentity,
			&ReplacementIdentity,
			nullptr,
			nullptr,
			StagedOriginalActorIdentities));
	TestFalse(TEXT("A second live original is excluded from replacement counterpart collection"),
		FPathFinderRouteMaintenance::IsMergeExternalCounterpartIdentity(
			&SecondLiveOriginalIdentity,
			&ReplacementIdentity,
			nullptr,
			nullptr,
			StagedOriginalActorIdentities));
	TestTrue(TEXT("An unrelated live counterpart remains collectable while originals are staged"),
		FPathFinderRouteMaintenance::IsMergeExternalCounterpartIdentity(
			&UnrelatedCounterpartIdentity,
			&ReplacementIdentity,
			nullptr,
			nullptr,
			StagedOriginalActorIdentities));
	return true;
}

#endif
