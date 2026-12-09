#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/GameInstance.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AutomationTest.h"
#include "PathFinderRouteOverlayComponent.h"
#include "PathFinderTrafficLoad.h"
#include "PathFinderVehicleSegmentOccupancy.h"

using namespace PathFinder::RouteOverlay;
using namespace PathFinder::Vehicle;

namespace PathFinder::Tests::TrafficLoad
{
	bool TestPathFinderNearlyEqual(FAutomationTestBase& Test, const TCHAR* What, const float Actual, const float Expected)
	{
		constexpr float Tolerance = 0.0001f;
		return Test.TestTrue(What, FMath::IsNearlyEqual(Actual, Expected, Tolerance));
	}

	bool TestPathFinderDirectionNearlyEqual(FAutomationTestBase& Test, const TCHAR* What, const FVector& Actual, const FVector& Expected)
	{
		constexpr float Tolerance = 0.0001f;
		return Test.TestTrue(What, Actual.GetSafeNormal().Equals(Expected.GetSafeNormal(), Tolerance));
	}
}

using namespace PathFinder::Tests::TrafficLoad;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadLabelRotationFollowsTrafficStripTest, "PathFinder.TrafficLoad.LabelRotationFollowsTrafficStrip", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadLabelRotationFollowsTrafficStripTest::RunTest(const FString& Parameters)
{
	const FVector LabelDirection = FVector::ForwardVector;
	const FRotator LabelRotation = UPathFinderRouteOverlayComponent::MakeHorizontalLabelRotation(LabelDirection);
	const FVector TextPlaneNormal = FRotationMatrix(LabelRotation).GetUnitAxis(EAxis::X);
	const FVector TextHorizontalDirection = FRotationMatrix(LabelRotation).GetUnitAxis(EAxis::Y);

	bool bPassed = true;
	bPassed &= TestPathFinderDirectionNearlyEqual(*this, TEXT("Label local X axis should face up so the text plane lies on the route strip."), TextPlaneNormal, FVector::UpVector);
	bPassed &= TestPathFinderDirectionNearlyEqual(*this, TEXT("Label local Y axis should follow the route strip direction."), TextHorizontalDirection, LabelDirection);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadSingleVehicleSamplesTest, "PathFinder.TrafficLoad.SingleVehicleSamples", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadSingleVehicleSamplesTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	for (int32 SampleIndex = 0; SampleIndex < 4; ++SampleIndex)
	{
		TrafficLoadWindow.AddVehicleCountSample(1);
	}

	return TestPathFinderNearlyEqual(*this, TEXT("One vehicle for four samples should be 4/120."), TrafficLoadWindow.GetLoad(), 4.0f / 120.0f);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadEventMaintainedOccupancyTest, "PathFinder.TrafficLoad.EventMaintainedOccupancy", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadEventMaintainedOccupancyTest::RunTest(const FString& Parameters)
{
	FPathFinderVehicleSegmentOccupancy Occupancy;
	UGameInstance* FirstVehicle = NewObject<UGameInstance>();
	UGameInstance* SecondVehicle = NewObject<UGameInstance>();

	bool bPassed = true;
	bPassed &= TestTrue(TEXT("The first segment transition should add the first vehicle."), Occupancy.UpdateVehicle(FirstVehicle, TEXT("A->B")));
	bPassed &= TestEqual(TEXT("The first segment should contain one vehicle."), Occupancy.GetVehicleCount(TEXT("A->B")), 1);
	bPassed &= TestFalse(TEXT("Repeating the same segment should not change membership."), Occupancy.UpdateVehicle(FirstVehicle, TEXT("A->B")));
	bPassed &= TestTrue(TEXT("A second vehicle should join the same segment."), Occupancy.UpdateVehicle(SecondVehicle, TEXT("A->B")));
	bPassed &= TestEqual(TEXT("The first segment should contain both vehicles."), Occupancy.GetVehicleCount(TEXT("A->B")), 2);

	bPassed &= TestTrue(TEXT("Moving the first vehicle should update both segment sets."), Occupancy.UpdateVehicle(FirstVehicle, TEXT("B->C")));
	bPassed &= TestEqual(TEXT("The previous segment should retain only the second vehicle."), Occupancy.GetVehicleCount(TEXT("A->B")), 1);
	bPassed &= TestEqual(TEXT("The next segment should contain the first vehicle."), Occupancy.GetVehicleCount(TEXT("B->C")), 1);

	bPassed &= TestTrue(TEXT("An invalid segment should remove the first vehicle from occupancy."), Occupancy.UpdateVehicle(FirstVehicle, FString()));
	bPassed &= TestEqual(TEXT("The invalidated segment should become empty."), Occupancy.GetVehicleCount(TEXT("B->C")), 0);
	bPassed &= TestTrue(TEXT("Vehicle removal should remove the remaining membership."), Occupancy.RemoveVehicle(SecondVehicle));
	bPassed &= TestEqual(TEXT("No vehicles should remain tracked."), Occupancy.GetTrackedVehicleCount(), 0);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadMultipleVehicleSamplesTest, "PathFinder.TrafficLoad.MultipleVehicleSamples", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadSparseHistoryTest, "PathFinder.TrafficLoad.SparseHistory", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadEventHistoryTest, "PathFinder.TrafficLoad.EventHistory", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadEventHistoryTest::RunTest(const FString& Parameters)
{
	FPathFinderVehicleSegmentOccupancy Occupancy;
	FPathFinderTrafficLoadHistory History;
	History.Tick(1.0, Occupancy);
	History.SetSegmentCount(TEXT("A->B"), 1);
	for (int32 Sample = 1; Sample <= 120; ++Sample)
	{
		History.Tick(1.0 + Sample * 0.5, Occupancy);
	}
	bool bPassed = TestPathFinderNearlyEqual(*this, TEXT("A stable count fills the window."), History.GetLoad(TEXT("A->B")), 1.0f);
	History.SetSegmentCount(TEXT("A->B"), 2);
	History.SetSegmentCount(TEXT("A->B"), 0);
	History.SetSegmentCount(TEXT("A->B"), 2);
	History.Tick(61.5, Occupancy);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Changes between samples coalesce."), History.GetLoad(TEXT("A->B")), 121.0f / 120.0f);
	History.SetSegmentCount(TEXT("A->B"), 0);
	History.Tick(121.5, Occupancy);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Missed slots expire stable history without invented samples."), History.GetLoad(TEXT("A->B")), 0.0f);
	return bPassed;
}

bool FPathFinderTrafficLoadSparseHistoryTest::RunTest(const FString& Parameters)
{
	FPathFinderVehicleSegmentOccupancy Occupancy;
	FPathFinderTrafficLoadHistory History;
	UGameInstance* Vehicle = NewObject<UGameInstance>();
	History.Tick(10.0, Occupancy);
	Occupancy.UpdateVehicle(Vehicle, TEXT("A->B"));
	History.SetSegmentCount(TEXT("A->B"), Occupancy.GetVehicleCount(TEXT("A->B")));
	History.Tick(10.5, Occupancy);
	History.Tick(10.6, Occupancy);
	bool bPassed = TestPathFinderNearlyEqual(*this, TEXT("Only the half-second tick records a sample."), History.GetLoad(TEXT("A->B")), 1.0f / 120.0f);
	Occupancy.UpdateVehicle(Vehicle, TEXT("B->C"));
	History.SetSegmentCount(TEXT("A->B"), Occupancy.GetVehicleCount(TEXT("A->B")));
	History.SetSegmentCount(TEXT("B->C"), Occupancy.GetVehicleCount(TEXT("B->C")));
	History.Tick(12.0, Occupancy);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Missed slots do not invent occupancy."), History.GetLoad(TEXT("B->C")), 1.0f / 120.0f);
	Occupancy.RemoveVehicle(Vehicle);
	History.SetSegmentCount(TEXT("B->C"), Occupancy.GetVehicleCount(TEXT("B->C")));
	History.Tick(70.5, Occupancy);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("The first sample expires after 120 slots."), History.GetLoad(TEXT("A->B")), 0.0f);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("A later sample remains until its own expiry."), History.GetLoad(TEXT("B->C")), 1.0f / 120.0f);
	History.Tick(72.0, Occupancy);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Idle slots expire the later sample."), History.GetLoad(TEXT("B->C")), 0.0f);
	History.Clear();
	return bPassed;
}

bool FPathFinderTrafficLoadMultipleVehicleSamplesTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	for (int32 SampleIndex = 0; SampleIndex < 4; ++SampleIndex)
	{
		TrafficLoadWindow.AddVehicleCountSample(2);
	}

	return TestPathFinderNearlyEqual(*this, TEXT("Two vehicles for four samples should be 8/120."), TrafficLoadWindow.GetLoad(), 8.0f / 120.0f);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadSustainedOccupancyTest, "PathFinder.TrafficLoad.SustainedOccupancy", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadSustainedOccupancyTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow OneVehicleWindow;
	FPathFinderTrafficLoadWindow TwoVehicleWindow;

	for (int32 SampleIndex = 0; SampleIndex < FPathFinderTrafficLoadWindow::WindowSampleCount; ++SampleIndex)
	{
		OneVehicleWindow.AddVehicleCountSample(1);
		TwoVehicleWindow.AddVehicleCountSample(2);
	}

	bool bPassed = true;
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("One sustained vehicle should have a load of 1.0."), OneVehicleWindow.GetLoad(), 1.0f);
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Two sustained vehicles should have a load of 2.0."), TwoVehicleWindow.GetLoad(), 2.0f);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadRollingWindowTest, "PathFinder.TrafficLoad.RollingWindow", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadRollingWindowTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	for (int32 SampleIndex = 0; SampleIndex < FPathFinderTrafficLoadWindow::WindowSampleCount; ++SampleIndex)
	{
		TrafficLoadWindow.AddVehicleCountSample(1);
	}

	for (int32 SampleIndex = 0; SampleIndex < FPathFinderTrafficLoadWindow::WindowSampleCount / 2; ++SampleIndex)
	{
		TrafficLoadWindow.AddVehicleCountSample(0);
	}

	bool bPassed = true;
	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Half the busy samples should remain after half a quiet window."), TrafficLoadWindow.GetLoad(), 0.5f);

	for (int32 SampleIndex = 0; SampleIndex < FPathFinderTrafficLoadWindow::WindowSampleCount / 2; ++SampleIndex)
	{
		TrafficLoadWindow.AddVehicleCountSample(0);
	}

	bPassed &= TestPathFinderNearlyEqual(*this, TEXT("Busy samples should expire after one quiet window."), TrafficLoadWindow.GetLoad(), 0.0f);
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadNegativeSamplesTest, "PathFinder.TrafficLoad.NegativeSamples", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadNegativeSamplesTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	TrafficLoadWindow.AddVehicleCountSample(-3);

	return TestPathFinderNearlyEqual(*this, TEXT("Negative vehicle samples should clamp to zero."), TrafficLoadWindow.GetLoad(), 0.0f);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadTextTest, "PathFinder.TrafficLoad.Text", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadTextTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow SparseOneVehicleWindow;
	FPathFinderTrafficLoadWindow SparseTwoVehicleWindow;
	FPathFinderTrafficLoadWindow SustainedOneVehicleWindow;
	FPathFinderTrafficLoadWindow SustainedTwoVehicleWindow;

	for (int32 SampleIndex = 0; SampleIndex < 4; ++SampleIndex)
	{
		SparseOneVehicleWindow.AddVehicleCountSample(1);
		SparseTwoVehicleWindow.AddVehicleCountSample(2);
	}

	for (int32 SampleIndex = 0; SampleIndex < FPathFinderTrafficLoadWindow::WindowSampleCount; ++SampleIndex)
	{
		SustainedOneVehicleWindow.AddVehicleCountSample(1);
		SustainedTwoVehicleWindow.AddVehicleCountSample(2);
	}

	bool bPassed = true;
	bPassed &= TestEqual(TEXT("One vehicle for four samples should show less than 0.1."), SparseOneVehicleWindow.GetLoadText(), FString(TEXT("<0.1")));
	bPassed &= TestEqual(TEXT("Two vehicles for four samples should show less than 0.1."), SparseTwoVehicleWindow.GetLoadText(), FString(TEXT("<0.1")));
	bPassed &= TestEqual(TEXT("One sustained vehicle should show 1.0."), SustainedOneVehicleWindow.GetLoadText(), FString(TEXT("1.0")));
	bPassed &= TestEqual(TEXT("Two sustained vehicles should show 2.0."), SustainedTwoVehicleWindow.GetLoadText(), FString(TEXT("2.0")));
	bPassed &= TestEqual(TEXT("A tiny positive average occupancy should remain visibly nonzero."), FPathFinderTrafficLoadWindow::FormatAverageOccupancyText(0.001f), FString(TEXT("<0.1")));
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadTextChangeTest, "PathFinder.TrafficLoad.TextChange", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadTextChangeTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	bool bPassed = TestEqual(TEXT("An empty window should show 0.0."), TrafficLoadWindow.GetLoadText(), FString(TEXT("0.0")));
	bPassed &= TestTrue(TEXT("The first positive sample should change text to less than 0.1."), TrafficLoadWindow.AddVehicleCountSample(1).bLoadTextChanged);
	bPassed &= TestEqual(TEXT("One positive sample should show less than 0.1."), TrafficLoadWindow.GetLoadText(), FString(TEXT("<0.1")));
	for (int32 SampleIndex = 0; SampleIndex < 10; ++SampleIndex)
	{
		bPassed &= TestFalse(TEXT("Samples two through eleven should leave the less-than-0.1 text unchanged."), TrafficLoadWindow.AddVehicleCountSample(1).bLoadTextChanged);
	}

	bPassed &= TestTrue(TEXT("The twelfth one-vehicle sample should change text to 0.1."), TrafficLoadWindow.AddVehicleCountSample(1).bLoadTextChanged);
	bPassed &= TestEqual(TEXT("Twelve positive samples should show 0.1."), TrafficLoadWindow.GetLoadText(), FString(TEXT("0.1")));
	bPassed &= TestFalse(TEXT("Adding a zero sample should keep the visible count unchanged at 0.1."), TrafficLoadWindow.AddVehicleCountSample(0).bLoadTextChanged);
	bPassed &= TestEqual(TEXT("Text should not change when the visible count is unchanged."), TrafficLoadWindow.GetLoadText(), FString(TEXT("0.1")));
	return bPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderTrafficLoadBucketChangeTest, "PathFinder.TrafficLoad.BucketChange", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTrafficLoadBucketChangeTest::RunTest(const FString& Parameters)
{
	FPathFinderTrafficLoadWindow TrafficLoadWindow;

	bool bPassed = true;
	bPassed &= TestTrue(TEXT("First occupied sample should change the traffic bucket from empty to low load."), TrafficLoadWindow.AddVehicleCountSample(1).bTrafficBucketChanged);
	bPassed &= TestEqual(TEXT("One occupied sample should be in the low-load bucket."), TrafficLoadWindow.GetTrafficBucket(), 1);

	for (int32 SampleIndex = 0; SampleIndex < 28; ++SampleIndex)
	{
		bPassed &= TestFalse(TEXT("Additional low-load samples should keep the same traffic bucket."), TrafficLoadWindow.AddVehicleCountSample(1).bTrafficBucketChanged);
	}

	bPassed &= TestTrue(TEXT("The thirtieth occupied sample should cross into the medium-load bucket."), TrafficLoadWindow.AddVehicleCountSample(1).bTrafficBucketChanged);
	bPassed &= TestEqual(TEXT("Thirty occupied samples should be in the medium-load bucket."), TrafficLoadWindow.GetTrafficBucket(), 2);
	return bPassed;
}

#endif
