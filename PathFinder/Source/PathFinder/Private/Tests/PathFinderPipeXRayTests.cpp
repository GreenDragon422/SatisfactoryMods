#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "PathFinderPipeXRayData.h"

using namespace PathFinder::PipeXRay;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRayDisplayStatesTest, "PathFinder.PipeXRay.DisplayStates",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRayDisplayStatesTest::RunTest(const FString& Parameters)
{
	FDisplayStates Display;
	Display.Observe(1, 0.0);
	Display.Observe(2, 0.25);
	Display.Observe(1, 0.5);
	TestEqual(TEXT("Transient state does not replace the current icons"), Display.Current, 1u);
	Display.Observe(2, 0.75);
	Display.Observe(2, 1.5);
	TestEqual(TEXT("Candidate is held for a full second"), Display.Current, 1u);
	Display.Observe(2, 1.75);
	TestEqual(TEXT("Stable candidate is displayed"), Display.Current, 2u);
	FDisplayStates NewPipe;
	NewPipe.Observe(4, 2.0);
	TestEqual(TEXT("New pipe starts with its own state"), NewPipe.Current, 4u);
	return true;
}

static_assert(static_cast<uint8>(EState::ThroughFlow) == 0 && static_cast<uint8>(EState::ConsumerIdle) == 15,
	"Pipe X-Ray icon indices must match state ordinals");
static_assert(Flag(EState::WrongDirection) == (1u << 14), "Pipe X-Ray flags must follow icon indices");

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRayFlowFractionTest, "PathFinder.PipeXRay.FlowFraction",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRayFlowFractionTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("Half flow"), FlowFraction(5.f, 10.f), 0.5f);
	TestEqual(TEXT("Same flow on lower tier is full"), FlowFraction(5.f, 5.f), 1.f);
	TestEqual(TEXT("Reverse magnitude"), FlowFraction(-5.f, 10.f), 0.5f);
	TestEqual(TEXT("Stopped flow"), FlowFraction(0.f, 10.f), 0.f);
	TestEqual(TEXT("Saturated flow"), FlowFraction(20.f, 10.f), 1.f);
	TestEqual(TEXT("Missing limit is unknown"), FlowFraction(0.f, 0.f), -1.f);
	TestEqual(TEXT("Negative limit is unknown"), FlowFraction(5.f, -1.f), -1.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPathFinderPipeXRayHistoryTest, "PathFinder.PipeXRay.History",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderPipeXRayHistoryTest::RunTest(const FString& Parameters)
{
	const uint32 FlowMask = Flag(EState::ThroughFlow) | Flag(EState::Trickle) | Flag(EState::Sloshing) | Flag(EState::Stalled);
	FHistory History;
	TestEqual(TEXT("First sample is not a stall"), History.Observe(0, 0, 1, 0, 1), 0u);
	TestEqual(TEXT("Priming does not classify before warmup"), History.Observe(1, 0, 1, 0.1f, 1), 0u);
	uint32 State = History.Observe(2, 0, 1, 0.2f, 1);
	TestTrue(TEXT("Priming indicates filling"), (State & Flag(EState::Filling)) != 0);
	TestEqual(TEXT("Priming is not stalled"), State & FlowMask, 0u);

	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, 0.4f, 1, 0.5f, 1);
	TestEqual(TEXT("Normal flow"), State & FlowMask, Flag(EState::ThroughFlow));
	TestTrue(TEXT("Forward integration"), FMath::IsNearlyEqual(History.ForwardVolumeM3, 1.6f));
	TestEqual(TEXT("No reverse flow"), History.ReverseVolumeM3, 0.0f);
	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, -0.02f, 1, 0.5f, 1);
	TestEqual(TEXT("Slow one way flow"), State & FlowMask, Flag(EState::Trickle));
	TestTrue(TEXT("Reverse integration"), History.ReverseVolumeM3 > 0);
	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, I % 2 ? -0.5f : 0.5f, 1, 0.5f, 1);
	TestEqual(TEXT("Substantial opposing flow"), State & FlowMask, Flag(EState::Sloshing));
	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, I < 2 ? 0.5f : -0.5f, 1, 0.5f, 1);
	TestEqual(TEXT("Single sustained direction change is not sloshing"), State & FlowMask, Flag(EState::ThroughFlow));
	History.Reset();
	const float NoisyTransition[] = {0.5f, 0.0001f, 0.0f, -0.5f, -0.5f};
	for (int32 I = 0; I < UE_ARRAY_COUNT(NoisyTransition); ++I)
		State = History.Observe(I, NoisyTransition[I], 1, 0.5f, 1);
	TestEqual(TEXT("Zero and noise do not add reversals"), State & FlowMask, Flag(EState::ThroughFlow));
	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, I % 2 ? -0.0001f : 0.0001f, 1, 0.5f, 1);
	TestEqual(TEXT("Noise is not sloshing"), State & FlowMask, Flag(EState::Stalled));
	History.Reset();
	for (int32 I = 0; I <= 4; ++I) State = History.Observe(I, 0.96f, 1, 0.8f - 0.05f * I, 1);
	TestTrue(TEXT("Sustained capacity"), (State & Flag(EState::AtFlowLimit)) != 0);
	TestTrue(TEXT("Draining"), (State & Flag(EState::Draining)) != 0);
	TestEqual(TEXT("Draining is not filling"), State & Flag(EState::Filling), 0u);
	State = History.Observe(5, 0.5f, 1, 1.1f, 1);
	TestTrue(TEXT("Overfilled is independent of warmup"), (State & Flag(EState::Overfilled)) != 0);
	State = History.Observe(6, 0.5f, 1, 1.001f, 1);
	TestTrue(TEXT("Slight overfill above nominal is reported"), (State & Flag(EState::Overfilled)) != 0);
	State = History.Observe(20, 0, 1, 0.5f, 1);
	TestEqual(TEXT("Gap restarts warmup"), State & FlowMask, 0u);
	TestEqual(TEXT("Gap clears integration"), History.ElapsedSeconds, 0.0f);
	State = History.Observe(19, 0, 1, 0.5f, 1);
	TestEqual(TEXT("Time reversal restarts warmup"), State & FlowMask, 0u);
	return true;
}
#endif
