#pragma once

#include "CoreMinimal.h"
#include "PathFinderVehicleSegmentOccupancy.h"

namespace PathFinder::RouteOverlay
{

struct FPathFinderTrafficLoadSampleResult
{
	bool bLoadTextChanged{false};
	bool bTrafficBucketChanged{false};
};

class FPathFinderTrafficLoadWindow
{
public:
	static constexpr int32 WindowSampleCount = 120;

	FPathFinderTrafficLoadSampleResult AddVehicleCountSample(const int32 VehicleCount)
	{
		VehicleCountSamples.Add(FMath::Max(0, VehicleCount));
		if (VehicleCountSamples.Num() > WindowSampleCount)
		{
			VehicleCountSamples.RemoveAt(0, VehicleCountSamples.Num() - WindowSampleCount, EAllowShrinking::No);
		}

		FPathFinderTrafficLoadSampleResult Result;
		const float VehicleLoad = GetLoad();
		const FString PreviousLoadText = CachedLoadText;
		CachedLoadText = FormatAverageOccupancyText(VehicleLoad);
		Result.bLoadTextChanged = CachedLoadText != PreviousLoadText;

		const int32 PreviousTrafficBucket = CachedTrafficBucket;
		CachedTrafficBucket = CalculateTrafficBucket(VehicleLoad);
		Result.bTrafficBucketChanged = CachedTrafficBucket != PreviousTrafficBucket;
		return Result;
	}

	float GetLoad() const
	{
		int32 VehicleCountSampleTotal = 0;
		for (const int32 VehicleCountSample : VehicleCountSamples)
		{
			VehicleCountSampleTotal += VehicleCountSample;
		}

		return static_cast<float>(VehicleCountSampleTotal) / static_cast<float>(WindowSampleCount);
	}

	const FString& GetLoadText() const
	{
		return CachedLoadText;
	}

	int32 GetTrafficBucket() const
	{
		return CachedTrafficBucket;
	}

public:
	static int32 CalculateTrafficBucket(const float VehicleLoad)
	{
		if (VehicleLoad <= 0.0f)
		{
			return 0;
		}

		if (VehicleLoad < 0.25f)
		{
			return 1;
		}

		if (VehicleLoad < 0.75f)
		{
			return 2;
		}

		return 3;
	}

	static FString FormatAverageOccupancyText(const float AverageOccupancy)
	{
		if (AverageOccupancy > 0.0f && AverageOccupancy < 0.1f)
		{
			return TEXT("<0.1");
		}

		return FString::Printf(TEXT("%.1f"), AverageOccupancy);
	}

private:
	TArray<int32> VehicleCountSamples;
	int32 CachedTrafficBucket{0};
	FString CachedLoadText{TEXT("0.0")};
};

// Record count changes at the next observation, rather than scanning all
// occupied segments at every sample. Unobserved slots remain zero.
class FPathFinderTrafficLoadHistory
{
public:
	void Clear()
	{
		Segments.Empty();
		InactiveSegments.Empty();
		ObservedSlots.Empty();
		NextSampleSeconds = 0.0;
		SlotSerial = 0;
		ObservationSerial = 0;
		CleanupCursor = 0;
	}

	void SetSegmentCount(const FString& SegmentKey, const int32 Count)
	{
		if (SegmentKey.IsEmpty())
		{
			return;
		}
		FSegmentHistory* Existing = Segments.Find(SegmentKey);
		if (Existing == nullptr && Count <= 0)
		{
			return;
		}
		FSegmentHistory& Segment = Existing != nullptr ? *Existing : Segments.Add(SegmentKey);
		const int32 NewCount = FMath::Max(0, Count);
		if (Segment.Count == NewCount)
		{
			return;
		}
		if (Segment.InactiveIndex != INDEX_NONE)
		{
			RemoveInactive(Segment.InactiveIndex);
			Segment.InactiveIndex = INDEX_NONE;
		}
		Segment.Count = NewCount;
		const uint64 EffectiveObservation = ObservationSerial + 1;
		if (!Segment.Changes.IsEmpty() && Segment.Changes.Last().Observation == EffectiveObservation)
		{
			Segment.Changes.Last().Count = NewCount;
		}
		else
		{
			Segment.Changes.Add({EffectiveObservation, NewCount});
			if (Segment.Changes.Num() > FPathFinderTrafficLoadWindow::WindowSampleCount + 1)
			{
				Segment.Changes.RemoveAt(0, 1, EAllowShrinking::No);
			}
		}
		if (NewCount == 0)
		{
			Segment.LastActiveSlot = SlotSerial;
			Segment.InactiveIndex = InactiveSegments.Add(SegmentKey);
		}
	}

	void Tick(const double Now, const Vehicle::FPathFinderVehicleSegmentOccupancy& /*Occupancy*/)
	{
		if (NextSampleSeconds == 0.0)
		{
			NextSampleSeconds = Now + 0.5;
			return;
		}
		if (Now < NextSampleSeconds)
		{
			return;
		}
		if (ObservedSlots.IsEmpty())
		{
			ObservedSlots.SetNumZeroed(FPathFinderTrafficLoadWindow::WindowSampleCount);
		}
		const double ElapsedSlots = FMath::FloorToDouble((Now - NextSampleSeconds) / 0.5) + 1.0;
		const uint64 Advance = static_cast<uint64>(ElapsedSlots);
		const int32 SlotsToClear = static_cast<int32>(FMath::Min(ElapsedSlots, static_cast<double>(FPathFinderTrafficLoadWindow::WindowSampleCount)));
		for (int32 Index = 0; Index < SlotsToClear; ++Index)
		{
			ObservedSlots[(SlotSerial + Advance - Index) % FPathFinderTrafficLoadWindow::WindowSampleCount] = 0;
		}
		SlotSerial += Advance;
		ObservedSlots[SlotSerial % FPathFinderTrafficLoadWindow::WindowSampleCount] = ++ObservationSerial;
		NextSampleSeconds += ElapsedSlots * 0.5;

		// Inspect a fixed number of inactive keys per tick; no expiry bucket can
		// cause a whole-world cleanup spike.
		for (int32 Index = 0; Index < 8 && !InactiveSegments.IsEmpty(); ++Index)
		{
			CleanupCursor %= InactiveSegments.Num();
			const FString Key = InactiveSegments[CleanupCursor];
			const FSegmentHistory& Segment = Segments.FindChecked(Key);
			if (SlotSerial - Segment.LastActiveSlot >= FPathFinderTrafficLoadWindow::WindowSampleCount)
			{
				RemoveInactive(CleanupCursor);
				Segments.Remove(Key);
			}
			else
			{
				++CleanupCursor;
			}
		}
	}

	float GetLoad(const FString& SegmentKey) const
	{
		const FSegmentHistory* Segment = Segments.Find(SegmentKey);
		if (Segment == nullptr || ObservedSlots.IsEmpty())
		{
			return 0.0f;
		}
		int32 Total = 0;
		int32 ChangeIndex = Segment->Changes.Num() - 1;
		const uint64 SlotsToVisit = FMath::Min(SlotSerial, static_cast<uint64>(FPathFinderTrafficLoadWindow::WindowSampleCount));
		for (uint64 Offset = 0; Offset < SlotsToVisit; ++Offset)
		{
			const uint64 Observation = ObservedSlots[(SlotSerial - Offset) % FPathFinderTrafficLoadWindow::WindowSampleCount];
			if (Observation == 0)
			{
				continue;
			}
			while (ChangeIndex >= 0 && Segment->Changes[ChangeIndex].Observation > Observation)
			{
				--ChangeIndex;
			}
			if (ChangeIndex >= 0)
			{
				Total += Segment->Changes[ChangeIndex].Count;
			}
		}
		return static_cast<float>(Total) / FPathFinderTrafficLoadWindow::WindowSampleCount;
	}

private:
	struct FCountChange
	{
		uint64 Observation;
		int32 Count;
	};
	struct FSegmentHistory
	{
		TArray<FCountChange> Changes;
		uint64 LastActiveSlot{0};
		int32 Count{0};
		int32 InactiveIndex{INDEX_NONE};
	};
	void RemoveInactive(const int32 Index)
	{
		const int32 LastIndex = InactiveSegments.Num() - 1;
		if (Index != LastIndex)
		{
			InactiveSegments[Index] = MoveTemp(InactiveSegments[LastIndex]);
			Segments.FindChecked(InactiveSegments[Index]).InactiveIndex = Index;
		}
		InactiveSegments.Pop(EAllowShrinking::No);
	}
	TMap<FString, FSegmentHistory> Segments;
	TArray<FString> InactiveSegments;
	TArray<uint64> ObservedSlots;
	double NextSampleSeconds{0.0};
	uint64 SlotSerial{0};
	uint64 ObservationSerial{0};
	int32 CleanupCursor{0};
};
}
