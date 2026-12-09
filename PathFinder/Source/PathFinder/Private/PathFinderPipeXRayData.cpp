#include "PathFinderPipeXRayData.h"

namespace PathFinder::PipeXRay
{
namespace Diagnostics
{
constexpr double WindowSeconds = 5.0;
constexpr double MaximumGapSeconds = 2.0;
constexpr double WarmupSeconds = 2.0;
constexpr int32 MaximumSamples = 512;
}

void FHistory::Reset()
{
	Samples.Reset();
	ForwardVolumeM3 = ReverseVolumeM3 = ElapsedSeconds = 0.0f;
}

float FlowFraction(float SignedFlow, float Limit)
{
	if (!FMath::IsFinite(SignedFlow) || !FMath::IsFinite(Limit) || Limit <= 0.0f) return -1.0f;
	return FMath::Clamp(FMath::Abs(SignedFlow) / Limit, 0.0f, 1.0f);
}

uint32 FHistory::Observe(double Now, float Flow, float Limit, float Volume, float Capacity)
{
	if (!FMath::IsFinite(Now) || !FMath::IsFinite(Flow))
	{
		Reset();
		return 0;
	}
	if (!Samples.IsEmpty() && (Now <= Samples.Last().Time || Now - Samples.Last().Time > Diagnostics::MaximumGapSeconds))
	{
		Reset();
	}
	const bool bValidVolume = FMath::IsFinite(Volume) && Volume >= 0.0f;
	const bool bValidCapacity = FMath::IsFinite(Capacity) && Capacity > 0.0f;
	Samples.Add({Now, Flow, FMath::IsFinite(Limit) && Limit > 0.0f ? Limit : 0.0f,
		bValidVolume ? Volume : -1.0f, bValidCapacity ? Capacity : 0.0f});
	while (Samples.Num() > 1 && (Samples.Num() > Diagnostics::MaximumSamples || Samples[1].Time <= Now - Diagnostics::WindowSeconds))
	{
		Samples.RemoveAt(0, 1, EAllowShrinking::No);
	}
	ForwardVolumeM3 = ReverseVolumeM3 = ElapsedSeconds = 0.0f;
	uint32 Result = bValidVolume && bValidCapacity && Volume > Capacity + KINDA_SMALL_NUMBER ? Flag(EState::Overfilled) : 0;
	if (Samples.Num() < 2) return Result;

	float LimitIntegral = 0.0f;
	float LimitedDuration = 0.0f;
	float AtLimitDuration = 0.0f;
	int32 FlowReversals = 0;
	int32 PreviousDirection = 0;
	bool bCompleteVolumeHistory = Samples[0].Volume >= 0.0f && Samples[0].Capacity > 0.0f;
	for (int32 Index = 1; Index < Samples.Num(); ++Index)
	{
		const FSample& A = Samples[Index - 1];
		const FSample& B = Samples[Index];
		const float FlowDeadband = FMath::Max(0.00001f, B.Limit * 0.001f);
		const int32 Direction = B.Flow > FlowDeadband ? 1 : (B.Flow < -FlowDeadband ? -1 : 0);
		if (Direction != 0)
		{
			if (PreviousDirection != 0 && Direction != PreviousDirection) ++FlowReversals;
			PreviousDirection = Direction;
		}
		bCompleteVolumeHistory &= B.Volume >= 0.0f && B.Capacity > 0.0f;
		const float Dt = static_cast<float>(B.Time - A.Time);
		// Integrate signed linear interpolation, splitting intervals that cross zero.
		if ((A.Flow < 0.0f && B.Flow > 0.0f) || (A.Flow > 0.0f && B.Flow < 0.0f))
		{
			const float FirstPart = FMath::Abs(A.Flow) / (FMath::Abs(A.Flow) + FMath::Abs(B.Flow));
			const float FirstVolume = 0.5f * FMath::Abs(A.Flow) * Dt * FirstPart;
			const float SecondVolume = 0.5f * FMath::Abs(B.Flow) * Dt * (1.0f - FirstPart);
			ForwardVolumeM3 += A.Flow > 0.0f ? FirstVolume : SecondVolume;
			ReverseVolumeM3 += A.Flow < 0.0f ? FirstVolume : SecondVolume;
		}
		else
		{
			const float Mean = (A.Flow + B.Flow) * 0.5f;
			ForwardVolumeM3 += FMath::Max(Mean, 0.0f) * Dt;
			ReverseVolumeM3 += FMath::Max(-Mean, 0.0f) * Dt;
		}
		ElapsedSeconds += Dt;
		if (A.Limit > 0.0f && B.Limit > 0.0f)
		{
			LimitIntegral += (A.Limit + B.Limit) * 0.5f * Dt;
			LimitedDuration += Dt;
			if (FMath::Abs(A.Flow) >= A.Limit * 0.95f && FMath::Abs(B.Flow) >= B.Limit * 0.95f)
				AtLimitDuration += Dt;
		}
	}
	if (ElapsedSeconds < Diagnostics::WarmupSeconds) return Result;

	const FSample& First = Samples[0];
	const FSample& Last = Samples.Last();
	bool bVolumeChanging = false;
	if (bCompleteVolumeHistory)
	{
		const float Delta = Last.Volume / Last.Capacity - First.Volume / First.Capacity;
		if (Delta > 0.01f) { Result |= Flag(EState::Filling); bVolumeChanging = true; }
		else if (Delta < -0.01f) { Result |= Flag(EState::Draining); bVolumeChanging = true; }
	}
	const float AverageLimit = LimitedDuration >= ElapsedSeconds * 0.8f ? LimitIntegral / LimitedDuration : 0.0f;
	const float Total = ForwardVolumeM3 + ReverseVolumeM3;
	const float AverageFlow = Total / ElapsedSeconds;
	const float Deadband = FMath::Max(0.00001f, AverageLimit * 0.001f);
	if (AverageFlow <= Deadband)
	{
		if (!bVolumeChanging) Result |= Flag(EState::Stalled);
	}
	else if (FlowReversals >= 2 && FMath::Min(ForwardVolumeM3, ReverseVolumeM3) >= Total * 0.2f &&
		FMath::Abs(ForwardVolumeM3 - ReverseVolumeM3) <= Total * 0.5f)
	{
		Result |= Flag(EState::Sloshing);
	}
	else if (AverageLimit > 0.0f && AverageFlow < AverageLimit * 0.05f)
	{
		Result |= Flag(EState::Trickle);
	}
	else Result |= Flag(EState::ThroughFlow);
	if (LimitedDuration >= ElapsedSeconds * 0.8f && AtLimitDuration >= ElapsedSeconds * 0.8f)
		Result |= Flag(EState::AtFlowLimit);
	return Result;
}
}
