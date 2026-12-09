#include "PathFinderVehicleLocatorComponent.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderVehicleLocatorPositionTest, "PathFinder.VehicleLocator.Position", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderVehicleLocatorPositionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FVector Position(99, 99, 99);
	const FVector VehiclePosition(12, 34, 56);
	const FVector ReplicatedPosition = FVector::ZeroVector;
	TestFalse(TEXT("Missing owner and replicated update defer marker creation"), UPathFinderVehicleLocatorComponent::ResolveMarkerPosition(nullptr, nullptr, Position));
	TestTrue(TEXT("Replicated world origin is valid"), UPathFinderVehicleLocatorComponent::ResolveMarkerPosition(nullptr, &ReplicatedPosition, Position));
	TestEqual(TEXT("World origin is retained"), Position, FVector::ZeroVector);
	TestTrue(TEXT("Available vehicle location overrides representation"), UPathFinderVehicleLocatorComponent::ResolveMarkerPosition(&VehiclePosition, &ReplicatedPosition, Position));
	TestEqual(TEXT("Vehicle location is used"), Position, VehiclePosition);
	TestFalse(TEXT("Simulated vehicle is not attached"), UPathFinderVehicleLocatorComponent::ShouldAttachMarker(true, true, true));
	TestTrue(TEXT("Physical vehicle attaches to its root"), UPathFinderVehicleLocatorComponent::ShouldAttachMarker(true, false, true));
	TestFalse(TEXT("Missing vehicle is not attached"), UPathFinderVehicleLocatorComponent::ShouldAttachMarker(false, false, true));
	TestFalse(TEXT("Missing root is not attached"), UPathFinderVehicleLocatorComponent::ShouldAttachMarker(true, false, false));
	return true;
}
#endif
