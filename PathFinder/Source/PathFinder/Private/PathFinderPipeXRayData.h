#pragma once

#include "CoreMinimal.h"

namespace PathFinder::PipeXRay
{
enum class EState : uint8
{
	ThroughFlow, Trickle, Sloshing, Stalled, Filling, Draining,
	PersistentFillDrop, BranchDraw, AtFlowLimit, Overfilled, OpenEnd,
	ValveClosed, PumpNoHead, HighPumpHead, WrongDirection, ConsumerIdle
};

constexpr uint32 Flag(EState State) { return uint32(1) << static_cast<uint8>(State); }

// Negative denotes unknown; zero is a valid stopped flow.
float FlowFraction(float SignedFlow, float Limit);

// Debounce each icon independently, so one changing condition cannot hide another.
struct FDisplayStates
{
	uint32 Current = 0;
	uint32 Candidate = 0;
	double CandidateSince[16] = {};
	bool bInitialized = false;

	void Observe(uint32 States, double Now)
	{
		if (!bInitialized) { Current = Candidate = States; bInitialized = true; return; }
		for (int32 Bit = 0; Bit < 16; ++Bit)
		{
			const uint32 Mask = 1u << Bit;
			if (((States ^ Candidate) & Mask) || Now < CandidateSince[Bit])
			{
				Candidate = (Candidate & ~Mask) | (States & Mask);
				CandidateSince[Bit] = Now;
			}
			else if (Now - CandidateSince[Bit] >= 1.0) Current = (Current & ~Mask) | (Candidate & Mask);
		}
	}
};

struct FNodeVisual
{
	TArray<FVector> Points;
	FVector Anchor = FVector::ZeroVector;
	FBox Bounds = FBox(ForceInit);
	float FillFraction = -1.0f;
	float SignedFlow = 0.0f;
	float FlowFraction = -1.0f;
	// Multiplied by SignedFlow: positive follows Points; zero means the mapping is unknown.
	float SplineFlowDirection = 0.0f;
	// Presentation-only direction sample; zero means stopped or unknown.
	float DisplayFlowDirection = 0.0f;
	double NextDetailUpdateAt = 0.0;
	bool bHasDetailUpdate = false;
	bool bIsPipe = false;
	uint32 States = 0;
	FDisplayStates DisplayStates;
	FString Detail;
};

struct FHistory
{
	uint32 Observe(double Now, float SignedFlowM3s, float FlowLimitM3s, float VolumeM3, float NominalCapacityM3);
	void Reset();

	// Integrated over the current observation window, not the pipe's lifetime.
	float ForwardVolumeM3 = 0.0f;
	float ReverseVolumeM3 = 0.0f;
	float ElapsedSeconds = 0.0f;

private:
	struct FSample { double Time; float Flow; float Limit; float Volume; float Capacity; };
	TArray<FSample> Samples;
};
}
