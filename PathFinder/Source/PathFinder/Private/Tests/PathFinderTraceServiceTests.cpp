#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "PathFinderTraceService.h"

using namespace PathFinder::Routing;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderTraceServiceCompletesStationAdjacentEndpointsTest,
	"PathFinder.TraceService.CompletesStationAdjacentEndpoints",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderTraceServiceCompletesStationAdjacentEndpointsTest::RunTest(const FString& Parameters)
{
	const FGuid StationNodeGuid = FGuid::NewGuid();
	const FGuid MiddleNodeGuid = FGuid::NewGuid();
	const FGuid DestinationNodeGuid = FGuid::NewGuid();

	TArray<FGuid> MissingStationEndpoint{MiddleNodeGuid, DestinationNodeGuid};
	FPathFinderTraceService::CompletePathEndpoints(StationNodeGuid, DestinationNodeGuid, MissingStationEndpoint);
	TestEqual(TEXT("The station endpoint is restored at the start of the traced path"), MissingStationEndpoint[0], StationNodeGuid);
	TestEqual(TEXT("The existing middle node remains after the station endpoint"), MissingStationEndpoint[1], MiddleNodeGuid);
	TestEqual(TEXT("The destination endpoint is not duplicated"), MissingStationEndpoint.Num(), 3);

	TArray<FGuid> MissingDestinationEndpoint{StationNodeGuid, MiddleNodeGuid};
	FPathFinderTraceService::CompletePathEndpoints(StationNodeGuid, DestinationNodeGuid, MissingDestinationEndpoint);
	TestEqual(TEXT("The destination endpoint is restored at the end of the traced path"), MissingDestinationEndpoint.Last(), DestinationNodeGuid);
	TestEqual(TEXT("The station endpoint is not duplicated"), MissingDestinationEndpoint.Num(), 3);

	return true;
}

#endif
