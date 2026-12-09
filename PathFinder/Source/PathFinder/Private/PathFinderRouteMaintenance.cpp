#include "PathFinderRouteMaintenance.h"
#include "PathFinderMendGeometry.h"

#include "Components/SplineComponent.h"
#include "Buildables/FGBuildable.h"
#include "FGBuildableSubsystem.h"
#include "Hologram/FGVehiclePathSegmentHologram.h"
#include "Hologram/HologramHelpers.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "WheeledVehicles/FGDockingStationIdentifier.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "WheeledVehicles/FGVehicleSubsystem.h"
#include "WheeledVehicles/FGWheeledVehicleIdentifier.h"

namespace
{
	constexpr int32 MaxMinimizeCounterparts = 32;
	constexpr int64 MaxMinimizeTotalSamplePoints = 4096;
	constexpr int64 MaxMinimizeSegmentPairComparisons = 65536;
	constexpr int32 MaxMinimizeContactIntervals = 64;
	constexpr int32 MaxMinimizePartitionCuts = 64;
	constexpr float MinimizeContactMergeToleranceCm = 2.0f;

	static bool ValidateMinimizeGeometryWorkBudget(const int32 GreenSampleCount, const TArray<int32>& CounterpartSampleCounts)
	{
		if (GreenSampleCount < 2 || CounterpartSampleCounts.Num() > MaxMinimizeCounterparts)
		{
			return false;
		}
		int64 TotalSamplePoints = GreenSampleCount;
		int64 TotalSegmentPairComparisons = 0;
		for (const int32 CounterpartSampleCount : CounterpartSampleCounts)
		{
			if (CounterpartSampleCount < 2)
			{
				return false;
			}
			TotalSamplePoints += CounterpartSampleCount;
			TotalSegmentPairComparisons += static_cast<int64>(GreenSampleCount - 1) * static_cast<int64>(CounterpartSampleCount - 1);
		}
		return TotalSamplePoints <= MaxMinimizeTotalSamplePoints
			&& TotalSegmentPairComparisons <= MaxMinimizeSegmentPairComparisons;
	}

	FPathFinderRouteMaintenanceResult MakeFailure(
		FString FailureReason,
		const EPathFinderRouteMaintenanceStatus Status = EPathFinderRouteMaintenanceStatus::Rejected)
	{
		FPathFinderRouteMaintenanceResult Result;
		Result.Status = Status;
		Result.FailureReason = MoveTemp(FailureReason);
		Result.DiagnosticDetails = TEXT("stage=preflight-rejected");
		return Result;
	}

	FPathFinderRouteMaintenanceResult MakePartialFailure(
		FString FailureReason,
		const EPathFinderRouteMaintenanceStatus Status = EPathFinderRouteMaintenanceStatus::CheckRoute)
	{
		FPathFinderRouteMaintenanceResult Result;
		Result.Outcome = EPathFinderRouteMaintenanceOutcome::NativePartialFailure;
		Result.Status = Status;
		Result.FailureReason = MoveTemp(FailureReason);
		Result.DiagnosticDetails = TEXT("stage=native-partial-failure");
		return Result;
	}

	FPathFinderRouteMaintenanceResult MakeSuccess(
		AFGVehiclePathNode* CreatedNode = nullptr,
		AFGVehiclePathSegment* ReplacementSegment = nullptr)
	{
		FPathFinderRouteMaintenanceResult Result;
		Result.Outcome = EPathFinderRouteMaintenanceOutcome::Applied;
		Result.Status = EPathFinderRouteMaintenanceStatus::Updated;
		Result.bSucceeded = true;
		Result.CreatedNode = CreatedNode;
		Result.ReplacementSegment = ReplacementSegment;
		Result.DiagnosticDetails = TEXT("stage=committed");
		return Result;
	}

	bool HasNoVehiclesOrReservations(const AFGVehiclePathSegment* Segment)
	{
		if (Segment == nullptr || !Segment->GetVehicles().IsEmpty())
		{
			return false;
		}

		for (int32 PathBlockIndex = 0; PathBlockIndex < Segment->GetVehiclePathBlocks().Num(); ++PathBlockIndex)
		{
			if (!Segment->CanCreateExclusiveBlockReservation_ThreadSafe(PathBlockIndex))
			{
				return false;
			}
		}

		return true;
	}

	constexpr int32 MaxMergeExternalCounterparts = 32;

	bool HasFiniteMergePath(const AFGVehiclePathSegment* const Segment)
	{
		const USplineComponent* const Spline = IsValid(Segment) ? Segment->GetSplineComponent() : nullptr;
		return Spline != nullptr && FMath::IsFinite(Spline->GetSplineLength()) && Spline->GetSplineLength() > 0.0f;
	}

	bool CollectMergeExternalCounterparts(
		const AFGVehiclePathSegment* const FirstSegment,
		const AFGVehiclePathSegment* const SecondSegment,
		TSet<const AFGVehiclePathSegment*>& OutCounterparts,
		const AFGVehiclePathSegment* const SegmentToIgnore = nullptr,
		const TSet<const void*>* const AdditionalActorIdentitiesToIgnore = nullptr)
	{
		OutCounterparts.Reset();
		if (FirstSegment == nullptr)
		{
			return false;
		}
		const TSet<const void*> EmptyActorIdentitiesToIgnore;
		const TSet<const void*>& ActorIdentitiesToIgnore = AdditionalActorIdentitiesToIgnore == nullptr
			? EmptyActorIdentitiesToIgnore
			: *AdditionalActorIdentitiesToIgnore;
		for (const AFGVehiclePathSegment* const Segment : { FirstSegment, SecondSegment })
		{
			if (Segment == nullptr)
			{
				continue;
			}
			if (!HasFiniteMergePath(Segment))
			{
				return false;
			}

			for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
			{
				for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
				{
					const AFGVehiclePathSegment* const Counterpart = Reference.Segment;
					if (!HasFiniteMergePath(Counterpart)
						|| !Counterpart->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
					{
						return false;
					}
					if (FPathFinderRouteMaintenance::IsMergeExternalCounterpartIdentity(
						Counterpart,
						FirstSegment,
						SecondSegment,
						SegmentToIgnore,
						ActorIdentitiesToIgnore))
					{
						OutCounterparts.Add(Counterpart);
						if (OutCounterparts.Num() > MaxMergeExternalCounterparts)
						{
							return false;
						}
					}
				}
			}
		}
		return true;
	}

	bool DoMergeCounterpartSetsMatch(
		const TSet<const AFGVehiclePathSegment*>& Left,
		const TSet<const AFGVehiclePathSegment*>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return false;
		}
		for (const AFGVehiclePathSegment* const Segment : Left)
		{
			if (!Right.Contains(Segment))
			{
				return false;
			}
		}
		return true;
	}

	FString DescribeMergeCounterpartSet(const TSet<const AFGVehiclePathSegment*>& Counterparts)
	{
		constexpr int32 MaximumDiagnosticReferences = 8;
		TArray<FString> Ids;
		Ids.Reserve(FMath::Min(Counterparts.Num(), MaximumDiagnosticReferences));
		for (const AFGVehiclePathSegment* const Counterpart : Counterparts)
		{
			if (Ids.Num() >= MaximumDiagnosticReferences)
			{
				break;
			}
			Ids.Add(Counterpart == nullptr ? TEXT("none") : Counterpart->GetFName().ToString());
		}
		Ids.Sort();
		return FString::Printf(TEXT("count=%d,truncated=%d,ids=[%s]"), Counterparts.Num(), Counterparts.Num() > Ids.Num() ? 1 : 0, *FString::Join(Ids, TEXT(",")));
	}

	FString DescribeMergeCounterpartDifference(
		const TSet<const AFGVehiclePathSegment*>& Expected,
		const TSet<const AFGVehiclePathSegment*>& Actual,
		const bool bMissing)
	{
		constexpr int32 MaximumDiagnosticReferences = 8;
		TArray<FString> Ids;
		int32 TotalDifferenceCount = 0;
		const TSet<const AFGVehiclePathSegment*>& Source = bMissing ? Expected : Actual;
		for (const AFGVehiclePathSegment* const Counterpart : Source)
		{
			if ((bMissing && !Actual.Contains(Counterpart)) || (!bMissing && !Expected.Contains(Counterpart)))
			{
				++TotalDifferenceCount;
				if (Ids.Num() < MaximumDiagnosticReferences)
				{
					Ids.Add(Counterpart == nullptr ? TEXT("none") : Counterpart->GetFName().ToString());
				}
			}
		}
		Ids.Sort();
		return FString::Printf(TEXT("count=%d,truncated=%d,ids=[%s]"), TotalDifferenceCount, TotalDifferenceCount > Ids.Num() ? 1 : 0, *FString::Join(Ids, TEXT(",")));
	}

	FString DescribeMergeBlockCoverage(const TSet<FPathFinderExternalBlockCoverage>& Coverage)
	{
		constexpr int32 MaximumDiagnosticReferences = 8;
		TArray<FString> References;
		References.Reserve(FMath::Min(Coverage.Num(), MaximumDiagnosticReferences));
		for (const FPathFinderExternalBlockCoverage& Entry : Coverage)
		{
			if (References.Num() >= MaximumDiagnosticReferences)
			{
				break;
			}
			const AFGVehiclePathSegment* const Counterpart = static_cast<const AFGVehiclePathSegment*>(Entry.ActorIdentity);
			References.Add(FString::Printf(TEXT("%s#%d"), Counterpart == nullptr ? TEXT("none") : *Counterpart->GetFName().ToString(), Entry.PathBlockIndex));
		}
		References.Sort();
		return FString::Printf(TEXT("count=%d,truncated=%d,ids=[%s]"), Coverage.Num(), Coverage.Num() > References.Num() ? 1 : 0, *FString::Join(References, TEXT(",")));
	}

	/** Bounds every reference walk without accepting a truncated coverage snapshot. */
	constexpr int32 MaxMergeExternalBlockReferences = MaxMergeExternalCounterparts * 16;

	bool CollectMergeExternalBlockCoverage(
		const AFGVehiclePathSegment* FirstSegment,
		const AFGVehiclePathSegment* SecondSegment,
		const AFGVehiclePathSegment* SegmentToIgnore,
		TSet<FPathFinderExternalBlockCoverage>& OutCoverage)
	{
		if (FirstSegment == nullptr)
		{
			return false;
		}

		OutCoverage.Reset();
		int32 VisitedReferenceCount = 0;
		for (const AFGVehiclePathSegment* const Segment : { FirstSegment, SecondSegment })
		{
			if (Segment == nullptr)
			{
				continue;
			}
			if (!HasFiniteMergePath(Segment))
			{
				return false;
			}

			for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
			{
				for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
				{
					if (++VisitedReferenceCount > MaxMergeExternalBlockReferences)
					{
						return false;
					}

					const AFGVehiclePathSegment* const Counterpart = Reference.Segment;
					if (!HasFiniteMergePath(Counterpart)
						|| !Counterpart->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
					{
						return false;
					}

					if (Counterpart != FirstSegment && Counterpart != SecondSegment && Counterpart != SegmentToIgnore)
					{
						OutCoverage.Add({ Counterpart, Reference.PathBlockIndex });
					}
				}
			}
		}

		return true;
	}

	bool HasReciprocalReplacementBlockReferences(const AFGVehiclePathSegment* ReplacementSegment)
	{
		if (!HasFiniteMergePath(ReplacementSegment))
		{
			return false;
		}

		int32 VisitedReferenceCount = 0;
		const TArray<FVehiclePathBlock>& ReplacementBlocks = ReplacementSegment->GetVehiclePathBlocks();
		for (int32 SourceBlockIndex = 0; SourceBlockIndex < ReplacementBlocks.Num(); ++SourceBlockIndex)
		{
			for (const FVehiclePathBlockReference& Reference : ReplacementBlocks[SourceBlockIndex].OverlappingBlocks)
			{
				if (++VisitedReferenceCount > MaxMergeExternalBlockReferences)
				{
					return false;
				}

				const AFGVehiclePathSegment* const Counterpart = Reference.Segment;
				if (!HasFiniteMergePath(Counterpart)
					|| !Counterpart->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
				{
					return false;
				}

				bool bFoundBackReference = false;
				for (const FVehiclePathBlockReference& BackReference : Counterpart->GetVehiclePathBlocks()[Reference.PathBlockIndex].OverlappingBlocks)
				{
					if (++VisitedReferenceCount > MaxMergeExternalBlockReferences)
					{
						return false;
					}

					if (BackReference.Segment == ReplacementSegment && BackReference.PathBlockIndex == SourceBlockIndex)
					{
						bFoundBackReference = true;
						break;
					}
				}

				if (!bFoundBackReference)
				{
					return false;
				}
			}
		}

		return true;
	}

	bool IsLegacySegment(const AFGVehiclePathSegment* Segment)
	{
		const FBoolProperty* const LegacyProperty = Segment == nullptr
			? nullptr
			: FindFProperty<FBoolProperty>(Segment->GetClass(), TEXT("mIsLegacyPath"));
		return LegacyProperty != nullptr && LegacyProperty->GetPropertyValue_InContainer(Segment);
	}

	struct FSplitRollbackSnapshot
	{
		UWorld* World = nullptr;
		TSubclassOf<AFGBuildable> SegmentClass;
		FTransform ActorTransform;
		TArray<FSplinePointData> LocalSplinePoints;
		AFGVehiclePathNode* StartNode = nullptr;
		AFGVehiclePathNode* EndNode = nullptr;
		UClass* HologramClass = nullptr;
		bool bLegacyPath = false;
	};

	bool SplinePointsMatch(const TArray<FSplinePointData>& Left, const TArray<FSplinePointData>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return false;
		}

		for (int32 PointIndex = 0; PointIndex < Left.Num(); ++PointIndex)
		{
			if (!Left[PointIndex].Location.Equals(Right[PointIndex].Location, KINDA_SMALL_NUMBER)
				|| !Left[PointIndex].ArriveTangent.Equals(Right[PointIndex].ArriveTangent, KINDA_SMALL_NUMBER)
				|| !Left[PointIndex].LeaveTangent.Equals(Right[PointIndex].LeaveTangent, KINDA_SMALL_NUMBER))
			{
				return false;
			}
		}

		return true;
	}

	constexpr float SplitGeometryToleranceCm = 2.0f;
	constexpr int32 SplitGeometrySamplesPerSpan = 4;
	constexpr int32 MaxSplitGeometrySamples = 256;

	USplineComponent* BuildTransientSpline(
		const TArray<FSplinePointData>& LocalPoints,
		const FTransform& Transform)
	{
		if (LocalPoints.Num() < 2 || Transform.ContainsNaN())
		{
			return nullptr;
		}

		USplineComponent* const Spline = NewObject<USplineComponent>(GetTransientPackage());
		if (Spline == nullptr)
		{
			return nullptr;
		}

		Spline->SetWorldTransform(Transform);
		Spline->ClearSplinePoints(false);
		for (int32 PointIndex = 0; PointIndex < LocalPoints.Num(); ++PointIndex)
		{
			const FSplinePointData& Point = LocalPoints[PointIndex];
			Spline->AddSplinePoint(Point.Location, ESplineCoordinateSpace::Local, false);
			Spline->SetTangentsAtSplinePoint(
				PointIndex,
				Point.ArriveTangent,
				Point.LeaveTangent,
				ESplineCoordinateSpace::Local,
				false);
		}
		Spline->UpdateSpline();
		return Spline;
	}

	bool AddSplitGeometrySampleFraction(TArray<float>& InOutFractions, const float Fraction)
	{
		if (!FMath::IsFinite(Fraction) || Fraction < -KINDA_SMALL_NUMBER || Fraction > 1.0f + KINDA_SMALL_NUMBER)
		{
			return false;
		}

		const float ClampedFraction = FMath::Clamp(Fraction, 0.0f, 1.0f);
		for (const float ExistingFraction : InOutFractions)
		{
			if (FMath::IsNearlyEqual(ExistingFraction, ClampedFraction, KINDA_SMALL_NUMBER))
			{
				return true;
			}
		}

		if (InOutFractions.Num() >= MaxSplitGeometrySamples)
		{
			return false;
		}

		InOutFractions.Add(ClampedFraction);
		return true;
	}

	bool AddSplitGeometrySpanSamples(
		const USplineComponent* const Spline,
		const float DistanceOffset,
		const float DistanceScale,
		TArray<float>& InOutFractions)
	{
		if (Spline == nullptr || !FMath::IsFinite(DistanceOffset) || !FMath::IsFinite(DistanceScale) || DistanceScale <= 0.0f)
		{
			return false;
		}

		const int32 SegmentCount = Spline->GetNumberOfSplineSegments();
		if (SegmentCount <= 0)
		{
			return false;
		}

		for (int32 SegmentIndex = 0; SegmentIndex < SegmentCount; ++SegmentIndex)
		{
			const float StartDistance = Spline->GetDistanceAlongSplineAtSplinePoint(SegmentIndex);
			const float EndDistance = Spline->GetDistanceAlongSplineAtSplinePoint(SegmentIndex + 1);
			if (!FMath::IsFinite(StartDistance) || !FMath::IsFinite(EndDistance) || EndDistance <= StartDistance)
			{
				return false;
			}

			for (int32 SampleIndex = 0; SampleIndex <= SplitGeometrySamplesPerSpan; ++SampleIndex)
			{
				const float SpanAlpha = static_cast<float>(SampleIndex) / static_cast<float>(SplitGeometrySamplesPerSpan);
				const float Fraction = (DistanceOffset + FMath::Lerp(StartDistance, EndDistance, SpanAlpha)) / DistanceScale;
				if (!AddSplitGeometrySampleFraction(InOutFractions, Fraction))
				{
					return false;
				}
			}
		}

		return true;
	}

	bool AreSplitGeometryLocationsNear(const FVector& Left, const FVector& Right)
	{
		return !Left.ContainsNaN()
			&& !Right.ContainsNaN()
			&& Left.Equals(Right, SplitGeometryToleranceCm);
	}

	struct FMergeCounterpartGeometrySnapshot
	{
		TWeakObjectPtr<AFGVehiclePathSegment> Actor;
		FTransform ActorTransform;
		TArray<FSplinePointData> LocalSplinePoints;
		TWeakObjectPtr<AFGVehiclePathNode> StartNode;
		TWeakObjectPtr<AFGVehiclePathNode> EndNode;
		int32 PathBlockCount = 0;
	};

	bool CaptureMergeCounterpartGeometrySnapshots(
		const TSet<const AFGVehiclePathSegment*>& Counterparts,
		TArray<FMergeCounterpartGeometrySnapshot>& OutSnapshots)
	{
		if (Counterparts.Num() > MaxMergeExternalCounterparts)
		{
			return false;
		}

		OutSnapshots.Reset();
		OutSnapshots.Reserve(Counterparts.Num());
		for (const AFGVehiclePathSegment* const Counterpart : Counterparts)
		{
			const USplineComponent* const Spline = Counterpart != nullptr ? Counterpart->GetSplineComponent() : nullptr;
			if (!HasFiniteMergePath(Counterpart) || Spline == nullptr
				|| Counterpart->GetStartNode() == nullptr || Counterpart->GetEndNode() == nullptr)
			{
				return false;
			}

			FMergeCounterpartGeometrySnapshot& Snapshot = OutSnapshots.Emplace_GetRef();
			Snapshot.Actor = const_cast<AFGVehiclePathSegment*>(Counterpart);
			Snapshot.ActorTransform = Counterpart->GetActorTransform();
			Snapshot.LocalSplinePoints = Spline->GetSplineData(ESplineCoordinateSpace::Local);
			Snapshot.StartNode = Counterpart->GetStartNode();
			Snapshot.EndNode = Counterpart->GetEndNode();
			Snapshot.PathBlockCount = Counterpart->GetVehiclePathBlocks().Num();
		}
		return true;
	}

	bool DoMergeCounterpartGeometrySnapshotsMatch(const TArray<FMergeCounterpartGeometrySnapshot>& Snapshots)
	{
		if (Snapshots.Num() > MaxMergeExternalCounterparts)
		{
			return false;
		}

		for (const FMergeCounterpartGeometrySnapshot& Snapshot : Snapshots)
		{
			const AFGVehiclePathSegment* const Counterpart = Snapshot.Actor.Get();
			const USplineComponent* const Spline = Counterpart != nullptr ? Counterpart->GetSplineComponent() : nullptr;
			if (!HasFiniteMergePath(Counterpart) || Spline == nullptr
				|| Counterpart->GetStartNode() != Snapshot.StartNode.Get()
				|| Counterpart->GetEndNode() != Snapshot.EndNode.Get()
				|| Counterpart->GetVehiclePathBlocks().Num() != Snapshot.PathBlockCount
				|| !Counterpart->GetActorTransform().Equals(Snapshot.ActorTransform, KINDA_SMALL_NUMBER)
				|| !SplinePointsMatch(Spline->GetSplineData(ESplineCoordinateSpace::Local), Snapshot.LocalSplinePoints))
			{
				return false;
			}
		}
		return true;
	}

	bool CaptureSplitRollbackSnapshot(const AFGVehiclePathSegment* Segment, FSplitRollbackSnapshot& OutSnapshot)
	{
		const USplineComponent* const Spline = Segment == nullptr ? nullptr : Segment->GetSplineComponent();
		const FBoolProperty* const LegacyProperty = Segment == nullptr
			? nullptr
			: FindFProperty<FBoolProperty>(Segment->GetClass(), TEXT("mIsLegacyPath"));
		if (Spline == nullptr || LegacyProperty == nullptr || Segment->GetWorld() == nullptr
			|| Segment->GetStartNode() == nullptr || Segment->GetEndNode() == nullptr)
		{
			return false;
		}

		OutSnapshot.World = Segment->GetWorld();
		OutSnapshot.SegmentClass = Segment->GetClass();
		OutSnapshot.ActorTransform = Segment->GetActorTransform();
		OutSnapshot.LocalSplinePoints = Spline->GetSplineData(ESplineCoordinateSpace::Local);
		OutSnapshot.StartNode = Segment->GetStartNode();
		OutSnapshot.EndNode = Segment->GetEndNode();
		OutSnapshot.HologramClass = FPathFinderRouteMaintenance::ResolveEffectiveHologramClass(Segment);
		OutSnapshot.bLegacyPath = LegacyProperty->GetPropertyValue_InContainer(Segment);
		return OutSnapshot.SegmentClass != nullptr && OutSnapshot.HologramClass != nullptr
			&& OutSnapshot.LocalSplinePoints.Num() >= 2;
	}

	AFGVehiclePathSegment* RestoreSplitRollbackSnapshot(const FSplitRollbackSnapshot& Snapshot, FString& OutFailureReason)
	{
		AFGBuildableSubsystem* const BuildableSubsystem = AFGBuildableSubsystem::Get(Snapshot.World);
		if (BuildableSubsystem == nullptr || Snapshot.SegmentClass == nullptr)
		{
			OutFailureReason = TEXT("The path buildable subsystem was unavailable for split recovery.");
			return nullptr;
		}

		AFGBuildable* const DeferredBuildable = BuildableSubsystem->BeginSpawnBuildable(Snapshot.SegmentClass, Snapshot.ActorTransform);
		AFGVehiclePathSegment* const RestoredSegment = Cast<AFGVehiclePathSegment>(DeferredBuildable);
		if (RestoredSegment == nullptr)
		{
			if (DeferredBuildable != nullptr)
			{
				DeferredBuildable->Destroy();
			}
			OutFailureReason = TEXT("The original vehicle path segment class could not be recreated for split recovery.");
			return nullptr;
		}

		RestoredSegment->SetSplinePointsAndValidatePath(Snapshot.LocalSplinePoints);
		RestoredSegment->SetNodeConnections(Snapshot.StartNode, Snapshot.EndNode);
		if (Snapshot.bLegacyPath)
		{
			RestoredSegment->SetLegacyConvertedPath();
		}
		RestoredSegment->FinishSpawning(Snapshot.ActorTransform);

		const USplineComponent* const RestoredSpline = RestoredSegment->GetSplineComponent();
		const bool bRestored = RestoredSegment->GetClass() == Snapshot.SegmentClass
			&& RestoredSegment->GetStartNode() == Snapshot.StartNode
			&& RestoredSegment->GetEndNode() == Snapshot.EndNode
			&& FPathFinderRouteMaintenance::ResolveEffectiveHologramClass(RestoredSegment) == Snapshot.HologramClass
			&& IsLegacySegment(RestoredSegment) == Snapshot.bLegacyPath
			&& RestoredSpline != nullptr
			&& SplinePointsMatch(RestoredSpline->GetSplineData(ESplineCoordinateSpace::Local), Snapshot.LocalSplinePoints);
		if (!bRestored)
		{
			RestoredSegment->Destroy();
			OutFailureReason = TEXT("The recreated segment did not preserve the original spline, endpoints, or settings.");
			return nullptr;
		}

		return RestoredSegment;
	}

	struct FSplitExternalTopologySnapshot
	{
		const AFGVehiclePathSegment* OriginalActor = nullptr;
		TSet<const AFGVehiclePathSegment*> Counterparts;
		TSet<FPathFinderExternalBlockCoverage> BlockCoverage;
		TArray<FMergeCounterpartGeometrySnapshot> Geometry;
	};

	bool CaptureSplitExternalTopologySnapshot(
		const AFGVehiclePathSegment* Segment,
		FSplitExternalTopologySnapshot& OutSnapshot)
	{
		OutSnapshot = {};
		OutSnapshot.OriginalActor = Segment;
		return CollectMergeExternalCounterparts(Segment, nullptr, OutSnapshot.Counterparts)
			&& !OutSnapshot.Counterparts.IsEmpty()
			&& CollectMergeExternalBlockCoverage(Segment, nullptr, nullptr, OutSnapshot.BlockCoverage)
			&& !OutSnapshot.BlockCoverage.IsEmpty()
			&& CaptureMergeCounterpartGeometrySnapshots(OutSnapshot.Counterparts, OutSnapshot.Geometry);
	}

	bool HasReciprocalSplitBlockReferences(
		const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
		const AFGVehiclePathSegment* FirstChild,
		const AFGVehiclePathSegment* SecondChild)
	{
		if (!HasFiniteMergePath(FirstChild))
		{
			return false;
		}

		int32 VisitedReferenceCount = 0;
		for (const FPathFinderExternalBlockCoverage& ExpectedEntry : ExpectedCoverage)
		{
			const AFGVehiclePathSegment* const Counterpart = static_cast<const AFGVehiclePathSegment*>(ExpectedEntry.ActorIdentity);
			if (!HasFiniteMergePath(Counterpart)
				|| !Counterpart->GetVehiclePathBlocks().IsValidIndex(ExpectedEntry.PathBlockIndex))
			{
				return false;
			}

			bool bFoundChildReference = false;
			for (const FVehiclePathBlockReference& Reference : Counterpart->GetVehiclePathBlocks()[ExpectedEntry.PathBlockIndex].OverlappingBlocks)
			{
				if (++VisitedReferenceCount > MaxMergeExternalBlockReferences)
				{
					return false;
				}
				if ((Reference.Segment == FirstChild || Reference.Segment == SecondChild)
					&& Reference.Segment != nullptr
					&& Reference.Segment->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
				{
					bFoundChildReference = true;
					break;
				}
			}
			if (!bFoundChildReference)
			{
				return false;
			}
		}

		return true;
	}

	bool HasNoStaleSplitBlockReferences(
		const AFGVehiclePathSegment* FirstSegment,
		const AFGVehiclePathSegment* SecondSegment,
		const TSet<const AFGVehiclePathSegment*>& ExternalCounterparts,
		const TSet<const AFGVehiclePathSegment*>& StaleActors)
	{
		int32 VisitedReferenceCount = 0;
		for (const AFGVehiclePathSegment* const Segment : { FirstSegment, SecondSegment })
		{
			if (Segment == nullptr)
			{
				continue;
			}
			if (!HasFiniteMergePath(Segment))
			{
				return false;
			}
			for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
			{
				for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
				{
					if (++VisitedReferenceCount > MaxMergeExternalBlockReferences || StaleActors.Contains(Reference.Segment))
					{
						return false;
					}
				}
			}
		}

		for (const AFGVehiclePathSegment* const Counterpart : ExternalCounterparts)
		{
			if (!HasFiniteMergePath(Counterpart))
			{
				return false;
			}
			for (const FVehiclePathBlock& Block : Counterpart->GetVehiclePathBlocks())
			{
				for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
				{
					if (++VisitedReferenceCount > MaxMergeExternalBlockReferences || StaleActors.Contains(Reference.Segment))
					{
						return false;
					}
				}
			}
		}

		return true;
	}

	bool ValidateSplitExternalTopology(
		const AFGVehiclePathSegment* FirstSegment,
		const AFGVehiclePathSegment* SecondSegment,
		const FSplitExternalTopologySnapshot& Snapshot,
		const TSet<const AFGVehiclePathSegment*>& StaleActors)
	{
		TSet<const AFGVehiclePathSegment*> ActualCounterparts;
		TSet<FPathFinderExternalBlockCoverage> ActualCoverage;
		return CollectMergeExternalCounterparts(FirstSegment, SecondSegment, ActualCounterparts)
			&& DoMergeCounterpartSetsMatch(Snapshot.Counterparts, ActualCounterparts)
			&& CollectMergeExternalBlockCoverage(FirstSegment, SecondSegment, nullptr, ActualCoverage)
			&& FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(Snapshot.BlockCoverage, ActualCoverage)
			&& FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(Snapshot.BlockCoverage, ActualCoverage)
			&& DoMergeCounterpartGeometrySnapshotsMatch(Snapshot.Geometry)
			&& HasReciprocalSplitBlockReferences(Snapshot.BlockCoverage, FirstSegment, SecondSegment)
			&& HasNoStaleSplitBlockReferences(FirstSegment, SecondSegment, Snapshot.Counterparts, StaleActors);
	}

	FPathFinderRouteMaintenanceResult RecoverInvalidNativeSplit(
		const FSplitRollbackSnapshot& Snapshot,
		AFGVehiclePathNode* CreatedNode,
		AFGVehiclePathSegment* FirstChild,
		AFGVehiclePathSegment* SecondChild,
		const FSplitExternalTopologySnapshot* ExternalTopologySnapshot,
		const FString& InvalidSplitReason)
	{
		FString RestoreFailureReason;
		AFGVehiclePathSegment* const RestoredSegment = RestoreSplitRollbackSnapshot(Snapshot, RestoreFailureReason);
		if (RestoredSegment == nullptr)
		{
			return MakePartialFailure(FString::Printf(
				TEXT("%s Recovery could not recreate the original segment: %s Manual route repair is required."),
				*InvalidSplitReason,
				*RestoreFailureReason));
		}

		const bool bFirstChildDestroyed = FirstChild->Destroy();
		const bool bSecondChildDestroyed = SecondChild->Destroy();
		if (!bFirstChildDestroyed || !bSecondChildDestroyed)
		{
			RestoredSegment->Destroy();
			return MakePartialFailure(FString::Printf(
				TEXT("%s Recovery recreated the original segment, but removing the invalid child segments failed; topology may be partially changed and requires manual repair."),
				*InvalidSplitReason));
		}

		if (!CreatedNode->Destroy())
		{
			return MakePartialFailure(FString::Printf(
				TEXT("%s The original segment geometry, endpoints, and settings were recreated, but the orphaned split node could not be removed."),
				*InvalidSplitReason));
		}

		if (ExternalTopologySnapshot != nullptr)
		{
			TSet<const AFGVehiclePathSegment*> StaleChildActors;
			StaleChildActors.Add(ExternalTopologySnapshot->OriginalActor);
			StaleChildActors.Add(FirstChild);
			StaleChildActors.Add(SecondChild);
			if (!ValidateSplitExternalTopology(RestoredSegment, nullptr, *ExternalTopologySnapshot, StaleChildActors))
			{
				return MakePartialFailure(FString::Printf(
					TEXT("%s Recovery recreated the original segment, but native overlap reconstruction did not preserve the validated external topology; manual route repair is required."),
					*InvalidSplitReason));
			}
		}

		return MakePartialFailure(FString::Printf(
			TEXT("%s The original segment geometry, endpoints, and settings were recreated; the replacement has a new actor identity."),
			*InvalidSplitReason));
	}

	FPathFinderRouteMaintenanceResult RollbackMergeAfterPartialCommit(
		const FSplitRollbackSnapshot& FirstSnapshot,
		const FSplitRollbackSnapshot& SecondSnapshot,
		AFGVehiclePathSegment* ReplacementSegment,
		const bool bFirstOriginalRemoved,
		const bool bSecondOriginalRemoved,
		const FString& FailureReason)
	{
		if (!bFirstOriginalRemoved && !bSecondOriginalRemoved)
		{
			if (!IsValid(ReplacementSegment) || ReplacementSegment->Destroy())
			{
				return MakePartialFailure(FString::Printf(
					TEXT("%s The original segments remain intact and the replacement was removed."),
					*FailureReason));
			}
			return MakePartialFailure(FString::Printf(
				TEXT("%s The original segments remain intact, but the replacement could not be removed; manual repair is required."),
				*FailureReason));
		}

		FString RestoreFailureReason;
		AFGVehiclePathSegment* const RestoredFirst = bFirstOriginalRemoved
			? RestoreSplitRollbackSnapshot(FirstSnapshot, RestoreFailureReason)
			: nullptr;
		if (bFirstOriginalRemoved && RestoredFirst == nullptr)
		{
			return MakePartialFailure(FString::Printf(
				TEXT("%s The first original segment could not be recreated: %s Manual repair is required."),
				*FailureReason,
				*RestoreFailureReason));
		}

		AFGVehiclePathSegment* const RestoredSecond = bSecondOriginalRemoved
			? RestoreSplitRollbackSnapshot(SecondSnapshot, RestoreFailureReason)
			: nullptr;
		if (bSecondOriginalRemoved && RestoredSecond == nullptr)
		{
			if (RestoredFirst != nullptr)
			{
				RestoredFirst->Destroy();
			}
			return MakePartialFailure(FString::Printf(
				TEXT("%s The second original segment could not be recreated: %s Manual repair is required."),
				*FailureReason,
				*RestoreFailureReason));
		}

		if (!IsValid(ReplacementSegment) || ReplacementSegment->Destroy())
		{
			return MakePartialFailure(FString::Printf(
				TEXT("%s The removed original segment geometry, endpoints, and settings were recreated; recreated segments have new actor identities."),
				*FailureReason));
		}

		if (RestoredFirst != nullptr)
		{
			RestoredFirst->Destroy();
		}
		if (RestoredSecond != nullptr)
		{
			RestoredSecond->Destroy();
		}
		return MakePartialFailure(FString::Printf(
			TEXT("%s Recovery could not remove the replacement after recreating originals; manual repair is required."),
			*FailureReason));
	}

	bool BuildMergedSplinePoints(
		const AFGVehiclePathSegment* FirstSegment,
		const AFGVehiclePathSegment* SecondSegment,
		TArray<FSplinePointData>& OutSplinePoints)
	{
		const USplineComponent* const FirstSpline = FirstSegment == nullptr ? nullptr : FirstSegment->GetSplineComponent();
		const USplineComponent* const SecondSpline = SecondSegment == nullptr ? nullptr : SecondSegment->GetSplineComponent();
		if (FirstSpline == nullptr || SecondSpline == nullptr
			|| !FirstSegment->GetActorScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER)
			|| !SecondSegment->GetActorScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER))
		{
			return false;
		}

		return FPathFinderRouteMaintenance::ConcatenateSplinePointData(
			FirstSpline->GetSplineData(ESplineCoordinateSpace::World),
			SecondSpline->GetSplineData(ESplineCoordinateSpace::World),
			FirstSegment->GetActorTransform(),
			OutSplinePoints);
	}
}

namespace PathFinder::RouteMaintenance
{
	EPathFinderRouteMaintenanceStatus GetLengthStatus(
		const float FirstLength,
		const float SecondLength,
		const FPathFinderRouteLengthLimits& Limits)
	{
		if (FirstLength < Limits.MinimumLength || SecondLength < Limits.MinimumLength)
		{
			return EPathFinderRouteMaintenanceStatus::SegmentTooShort;
		}
		if (FirstLength > Limits.MaximumLength || SecondLength > Limits.MaximumLength)
		{
			return EPathFinderRouteMaintenanceStatus::SegmentTooLong;
		}
		return EPathFinderRouteMaintenanceStatus::Rejected;
	}
}

bool FPathFinderRouteLengthLimits::IsValid() const
{
	return FMath::IsFinite(MinimumLength)
		&& FMath::IsFinite(MaximumLength)
		&& MinimumLength >= 0.0f
		&& MaximumLength >= MinimumLength;
}

UClass* FPathFinderRouteMaintenance::ResolveEffectiveHologramClass(const AFGVehiclePathSegment* const Segment)
{
	if (Segment == nullptr)
	{
		return nullptr;
	}

	const FClassProperty* const HologramClassProperty = FindFProperty<FClassProperty>(
		Segment->GetClass(),
		TEXT("mHologramClass"));
	UClass* const HologramClass = HologramClassProperty == nullptr
		? nullptr
		: Cast<UClass>(HologramClassProperty->GetObjectPropertyValue_InContainer(Segment));
	return HologramClass != nullptr && HologramClass->IsChildOf(AFGVehiclePathSegmentHologram::StaticClass())
		? HologramClass
		: nullptr;
}

bool FPathFinderRouteMaintenance::AreSplitChildLengthsWithinLimits(
	const float FirstChildLength,
	const float SecondChildLength,
	const FPathFinderRouteLengthLimits& Limits)
{
	return Limits.IsValid()
		&& FMath::IsFinite(FirstChildLength)
		&& FMath::IsFinite(SecondChildLength)
		&& FirstChildLength >= Limits.MinimumLength
		&& FirstChildLength <= Limits.MaximumLength
		&& SecondChildLength >= Limits.MinimumLength
		&& SecondChildLength <= Limits.MaximumLength;
}

bool FPathFinderRouteMaintenance::ConcatenateSplinePointData(
	const TArray<FSplinePointData>& FirstWorldPoints,
	const TArray<FSplinePointData>& SecondWorldPoints,
	const FTransform& TargetTransform,
	TArray<FSplinePointData>& OutSplinePoints)
{
	if (FirstWorldPoints.Num() < 2 || SecondWorldPoints.Num() < 2
		|| !FirstWorldPoints.Last().Location.Equals(SecondWorldPoints[0].Location, 1.0f))
	{
		return false;
	}

	auto ToTargetLocal = [&TargetTransform](const FSplinePointData& WorldPoint)
	{
		return FSplinePointData(
			TargetTransform.InverseTransformPosition(WorldPoint.Location),
			TargetTransform.InverseTransformVectorNoScale(WorldPoint.ArriveTangent),
			TargetTransform.InverseTransformVectorNoScale(WorldPoint.LeaveTangent));
	};

	OutSplinePoints.Reset(FirstWorldPoints.Num() + SecondWorldPoints.Num() - 1);
	for (const FSplinePointData& Point : FirstWorldPoints)
	{
		OutSplinePoints.Add(ToTargetLocal(Point));
	}

	const FSplinePointData SharedSecondPoint = ToTargetLocal(SecondWorldPoints[0]);
	OutSplinePoints.Last().LeaveTangent = SharedSecondPoint.LeaveTangent;
	for (int32 PointIndex = 1; PointIndex < SecondWorldPoints.Num(); ++PointIndex)
	{
		OutSplinePoints.Add(ToTargetLocal(SecondWorldPoints[PointIndex]));
	}

	return true;
}

bool FPathFinderRouteMaintenance::DoesSplitSplineGeometryPreserveOriginal(
	const TArray<FSplinePointData>& OriginalLocalPoints,
	const FTransform& OriginalTransform,
	const float SplitInputKey,
	const TArray<FSplinePointData>& FirstChildWorldPoints,
	const TArray<FSplinePointData>& SecondChildWorldPoints)
{
	if (!FMath::IsFinite(SplitInputKey))
	{
		return false;
	}

	USplineComponent* const OriginalSpline = BuildTransientSpline(OriginalLocalPoints, OriginalTransform);
	USplineComponent* const FirstChildSpline = BuildTransientSpline(FirstChildWorldPoints, FTransform::Identity);
	USplineComponent* const SecondChildSpline = BuildTransientSpline(SecondChildWorldPoints, FTransform::Identity);
	if (OriginalSpline == nullptr || FirstChildSpline == nullptr || SecondChildSpline == nullptr)
	{
		return false;
	}
	const float FirstInputKey = OriginalSpline->GetInputKeyValueAtSplinePoint(0);
	const float LastInputKey = OriginalSpline->GetInputKeyValueAtSplinePoint(OriginalSpline->GetNumberOfSplinePoints() - 1);
	if (!FMath::IsFinite(FirstInputKey) || !FMath::IsFinite(LastInputKey)
		|| SplitInputKey <= FirstInputKey || SplitInputKey >= LastInputKey)
	{
		return false;
	}

	const int32 TotalSpanCount = OriginalSpline->GetNumberOfSplineSegments()
		+ FirstChildSpline->GetNumberOfSplineSegments()
		+ SecondChildSpline->GetNumberOfSplineSegments();
	if (TotalSpanCount <= 0
		|| static_cast<int64>(TotalSpanCount) * SplitGeometrySamplesPerSpan + 1 > MaxSplitGeometrySamples)
	{
		return false;
	}

	const float OriginalLength = OriginalSpline->GetSplineLength();
	const float FirstChildLength = FirstChildSpline->GetSplineLength();
	const float SecondChildLength = SecondChildSpline->GetSplineLength();
	const float ChildUnionLength = FirstChildLength + SecondChildLength;
	if (!FMath::IsFinite(OriginalLength) || !FMath::IsFinite(FirstChildLength) || !FMath::IsFinite(SecondChildLength) || !FMath::IsFinite(ChildUnionLength)
		|| OriginalLength <= 0.0f || FirstChildLength <= 0.0f || SecondChildLength <= 0.0f
		|| FMath::Abs(OriginalLength - ChildUnionLength) > SplitGeometryToleranceCm)
	{
		return false;
	}

	const FVector OriginalStart = OriginalSpline->GetLocationAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World);
	const FVector OriginalSplit = OriginalSpline->GetLocationAtSplineInputKey(SplitInputKey, ESplineCoordinateSpace::World);
	const FVector OriginalEnd = OriginalSpline->GetLocationAtDistanceAlongSpline(OriginalLength, ESplineCoordinateSpace::World);
	const FVector FirstChildStart = FirstChildSpline->GetLocationAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World);
	const FVector FirstChildEnd = FirstChildSpline->GetLocationAtDistanceAlongSpline(FirstChildLength, ESplineCoordinateSpace::World);
	const FVector SecondChildStart = SecondChildSpline->GetLocationAtDistanceAlongSpline(0.0f, ESplineCoordinateSpace::World);
	const FVector SecondChildEnd = SecondChildSpline->GetLocationAtDistanceAlongSpline(SecondChildLength, ESplineCoordinateSpace::World);
	if (!AreSplitGeometryLocationsNear(OriginalStart, FirstChildStart)
		|| !AreSplitGeometryLocationsNear(OriginalSplit, FirstChildEnd)
		|| !AreSplitGeometryLocationsNear(OriginalSplit, SecondChildStart)
		|| !AreSplitGeometryLocationsNear(OriginalEnd, SecondChildEnd))
	{
		return false;
	}

	TArray<float> SampleFractions;
	SampleFractions.Reserve(1 + TotalSpanCount * SplitGeometrySamplesPerSpan);
	if (!AddSplitGeometrySpanSamples(OriginalSpline, 0.0f, OriginalLength, SampleFractions)
		|| !AddSplitGeometrySpanSamples(FirstChildSpline, 0.0f, ChildUnionLength, SampleFractions)
		|| !AddSplitGeometrySpanSamples(SecondChildSpline, FirstChildLength, ChildUnionLength, SampleFractions))
	{
		return false;
	}

	for (const float Fraction : SampleFractions)
	{
		const FVector OriginalLocation = OriginalSpline->GetLocationAtDistanceAlongSpline(Fraction * OriginalLength, ESplineCoordinateSpace::World);
		const float ChildDistance = Fraction * ChildUnionLength;
		const FVector ChildLocation = ChildDistance <= FirstChildLength
			? FirstChildSpline->GetLocationAtDistanceAlongSpline(ChildDistance, ESplineCoordinateSpace::World)
			: SecondChildSpline->GetLocationAtDistanceAlongSpline(ChildDistance - FirstChildLength, ESplineCoordinateSpace::World);
		if (!AreSplitGeometryLocationsNear(OriginalLocation, ChildLocation))
		{
			return false;
		}
	}

	return true;
}

bool FPathFinderRouteMaintenance::TryGetEffectiveLengthLimits(
	UClass* EffectiveHologramClass,
	FPathFinderRouteLengthLimits& OutLimits,
	FString& OutFailureReason)
{
	if (EffectiveHologramClass == nullptr
		|| !EffectiveHologramClass->IsChildOf(AFGVehiclePathSegmentHologram::StaticClass()))
	{
		OutFailureReason = TEXT("The selected path's vehicle-segment hologram class is unavailable.");
		return false;
	}

	const UObject* const HologramCDO = EffectiveHologramClass->GetDefaultObject();
	const FFloatProperty* const MinimumProperty = FindFProperty<FFloatProperty>(
		EffectiveHologramClass,
		TEXT("mMinPathLength"));
	const FFloatProperty* const MaximumProperty = FindFProperty<FFloatProperty>(
		EffectiveHologramClass,
		TEXT("mMaxPathLength"));
	if (HologramCDO == nullptr || MinimumProperty == nullptr || MaximumProperty == nullptr)
	{
		OutFailureReason = TEXT("The selected path's hologram does not expose its runtime path-length limits.");
		return false;
	}

	OutLimits.MinimumLength = MinimumProperty->GetPropertyValue_InContainer(HologramCDO);
	OutLimits.MaximumLength = MaximumProperty->GetPropertyValue_InContainer(HologramCDO);
	if (!OutLimits.IsValid())
	{
		OutFailureReason = TEXT("The selected path's hologram has invalid runtime path-length limits.");
		return false;
	}

	return true;
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::QuerySplitGeometry(
	const AFGVehiclePathSegment* const Segment,
	const float SplitDistanceAlongSpline,
	UClass* const EffectiveHologramClass)
{
	if (Segment == nullptr)
	{
		return MakeFailure(TEXT("No vehicle path segment was selected."));
	}

	FPathFinderRouteLengthLimits Limits;
	FString FailureReason;
	if (!TryGetEffectiveLengthLimits(EffectiveHologramClass, Limits, FailureReason))
	{
		return MakeFailure(MoveTemp(FailureReason));
	}

	const USplineComponent* const Spline = Segment->GetSplineComponent();
	if (Spline == nullptr)
	{
		return MakeFailure(TEXT("The selected vehicle path segment has no spline."));
	}

	const float TotalLength = Spline->GetSplineLength();
	if (!FMath::IsFinite(TotalLength) || TotalLength <= 0.0f || !FMath::IsFinite(SplitDistanceAlongSpline))
	{
		return MakeFailure(TEXT("The selected vehicle path segment has an invalid spline length or split distance."));
	}

	const float RemainingLength = TotalLength - SplitDistanceAlongSpline;
	const EPathFinderRouteMaintenanceStatus LengthStatus = PathFinder::RouteMaintenance::GetLengthStatus(SplitDistanceAlongSpline, RemainingLength, Limits);
	if (LengthStatus != EPathFinderRouteMaintenanceStatus::Rejected)
	{
		return MakeFailure(TEXT("The two split child segments would violate the selected path's runtime length limits."), LengthStatus);
	}

	return MakeSuccess(nullptr);
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::ExecuteSplitServer(
	AFGVehiclePathSegment* const Segment,
	const float SplitDistanceAlongSpline,
	UClass* const EffectiveHologramClass)
{
	if (Segment == nullptr || !Segment->HasAuthority())
	{
		return MakeFailure(TEXT("Route maintenance must execute on the server against a live vehicle path segment."));
	}

	UClass* const ResolvedHologramClass = EffectiveHologramClass != nullptr
		? EffectiveHologramClass
		: ResolveEffectiveHologramClass(Segment);
	if (ResolvedHologramClass == nullptr)
	{
		return MakeFailure(TEXT("The selected vehicle path segment has no usable hologram class."));
	}

	const FPathFinderRouteMaintenanceResult GeometryResult = QuerySplitGeometry(
		Segment,
		SplitDistanceAlongSpline,
		ResolvedHologramClass);
	if (!GeometryResult.bSucceeded)
	{
		return GeometryResult;
	}

	if (!Segment->GetVehicles().IsEmpty())
	{
		return MakeFailure(TEXT("The selected vehicle path segment is occupied by a vehicle."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
	}

	const int32 PathBlockCount = Segment->GetVehiclePathBlocks().Num();
	for (int32 PathBlockIndex = 0; PathBlockIndex < PathBlockCount; ++PathBlockIndex)
	{
		if (!Segment->CanCreateExclusiveBlockReservation_ThreadSafe(PathBlockIndex))
		{
			return MakeFailure(TEXT("The selected vehicle path segment has an active or unknown path-block reservation."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
		}
	}

	const bool bIsJunctionBlock = Segment->IsJunctionBlock();
	FSplitExternalTopologySnapshot ExternalTopologySnapshot;
	const FSplitExternalTopologySnapshot* ExternalTopologySnapshotToValidate = nullptr;
	if (bIsJunctionBlock)
	{
		if (!CaptureSplitExternalTopologySnapshot(Segment, ExternalTopologySnapshot))
		{
			return MakeFailure(TEXT("The overlapping junction no longer has a bounded external counterpart, block-coverage, and geometry snapshot for native split validation."), EPathFinderRouteMaintenanceStatus::CheckRoute);
		}
		ExternalTopologySnapshotToValidate = &ExternalTopologySnapshot;
	}

	FSplitRollbackSnapshot RollbackSnapshot;
	if (!CaptureSplitRollbackSnapshot(Segment, RollbackSnapshot))
	{
		return MakeFailure(TEXT("The selected vehicle path segment cannot be safely snapshotted for split recovery."));
	}
	float SplitInputKey = 0.0f;
	if (bIsJunctionBlock)
	{
		const USplineComponent* const OriginalSpline = Segment->GetSplineComponent();
		SplitInputKey = OriginalSpline == nullptr
			? INDEX_NONE
			: OriginalSpline->GetInputKeyValueAtDistanceAlongSpline(SplitDistanceAlongSpline);
		if (OriginalSpline == nullptr || !FMath::IsFinite(SplitInputKey))
		{
			return MakeFailure(TEXT("The selected vehicle path segment could not resolve its native split input key for geometry preservation."));
		}
	}

	AFGVehiclePathNode* const CreatedNode = Segment->Split(SplitDistanceAlongSpline);
	if (CreatedNode == nullptr)
	{
		return MakePartialFailure(TEXT("The native vehicle-path split returned no connecting node; the engine did not provide enough state to prove or recover topology."));
	}

	const TArray<AFGVehiclePathSegment*>& ArrivingConnections = CreatedNode->GetArrivingConnections();
	const TArray<AFGVehiclePathSegment*>& LeavingConnections = CreatedNode->GetLeavingConnections();
	if (ArrivingConnections.Num() != 1 || LeavingConnections.Num() != 1
		|| ArrivingConnections[0] == nullptr || LeavingConnections[0] == nullptr
		|| ArrivingConnections[0] == LeavingConnections[0]
		|| ArrivingConnections[0]->GetEndNode() != CreatedNode
		|| LeavingConnections[0]->GetStartNode() != CreatedNode
		|| ArrivingConnections[0]->GetStartNode() != RollbackSnapshot.StartNode
		|| LeavingConnections[0]->GetEndNode() != RollbackSnapshot.EndNode)
	{
		return MakePartialFailure(TEXT("The native split completed with unexpected child topology; the engine did not expose both child segments for safe recovery."));
	}
	const USplineComponent* const FirstChildSpline = ArrivingConnections[0]->GetSplineComponent();
	const USplineComponent* const SecondChildSpline = LeavingConnections[0]->GetSplineComponent();
	if (FirstChildSpline == nullptr || SecondChildSpline == nullptr
		|| (bIsJunctionBlock && !DoesSplitSplineGeometryPreserveOriginal(
			RollbackSnapshot.LocalSplinePoints,
			RollbackSnapshot.ActorTransform,
			SplitInputKey,
			FirstChildSpline->GetSplineData(ESplineCoordinateSpace::World),
			SecondChildSpline->GetSplineData(ESplineCoordinateSpace::World))))
	{
		return RecoverInvalidNativeSplit(
			RollbackSnapshot,
			CreatedNode,
			ArrivingConnections[0],
			LeavingConnections[0],
			ExternalTopologySnapshotToValidate,
			TEXT("The native split did not preserve every original cubic spline piece across its child segments."));
	}

	if (ExternalTopologySnapshotToValidate != nullptr)
	{
		TSet<const AFGVehiclePathSegment*> StaleOriginalActors;
		StaleOriginalActors.Add(ExternalTopologySnapshotToValidate->OriginalActor);
		if (!ValidateSplitExternalTopology(
			ArrivingConnections[0],
			LeavingConnections[0],
			*ExternalTopologySnapshotToValidate,
			StaleOriginalActors))
		{
			return RecoverInvalidNativeSplit(
				RollbackSnapshot,
				CreatedNode,
				ArrivingConnections[0],
				LeavingConnections[0],
				ExternalTopologySnapshotToValidate,
				TEXT("The native split did not preserve external overlap identities, block coverage, reciprocal references, or counterpart geometry."));
		}
	}

	FPathFinderRouteLengthLimits Limits;
	FString FailureReason;
	if (!TryGetEffectiveLengthLimits(ResolvedHologramClass, Limits, FailureReason))
	{
		return RecoverInvalidNativeSplit(
			RollbackSnapshot,
			CreatedNode,
			ArrivingConnections[0],
			LeavingConnections[0],
			ExternalTopologySnapshotToValidate,
			MoveTemp(FailureReason));
	}

	if (FirstChildSpline == nullptr || SecondChildSpline == nullptr
		|| !AreSplitChildLengthsWithinLimits(
			FirstChildSpline->GetSplineLength(),
			SecondChildSpline->GetSplineLength(),
			Limits))
	{
		return RecoverInvalidNativeSplit(
			RollbackSnapshot,
			CreatedNode,
			ArrivingConnections[0],
			LeavingConnections[0],
			ExternalTopologySnapshotToValidate,
			TEXT("The native split completed with child lengths outside the runtime limits."));
	}

	return MakeSuccess(CreatedNode);
}

bool FPathFinderRouteMaintenance::DoesExternalBlockCoverageContain(
	const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
	const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage)
{
	for (const FPathFinderExternalBlockCoverage& ExpectedEntry : ExpectedCoverage)
	{
		if (!ActualCoverage.Contains(ExpectedEntry))
		{
			return false;
		}
	}

	return true;
}

bool FPathFinderRouteMaintenance::IsMergeExternalCounterpartIdentity(
	const void* const CandidateIdentity,
	const void* const FirstSegmentIdentity,
	const void* const SecondSegmentIdentity,
	const void* const SegmentIdentityToIgnore,
	const TSet<const void*>& AdditionalActorIdentitiesToIgnore)
{
	return CandidateIdentity != FirstSegmentIdentity
		&& CandidateIdentity != SecondSegmentIdentity
		&& CandidateIdentity != SegmentIdentityToIgnore
		&& !AdditionalActorIdentitiesToIgnore.Contains(CandidateIdentity);
}

bool FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(
	const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
	const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage)
{
	const TSet<const void*> IgnoredActorIdentities;
	return DoesExternalBlockCoverageUseOnlyExpectedActors(ExpectedCoverage, ActualCoverage, IgnoredActorIdentities);
}

bool FPathFinderRouteMaintenance::DoesStagedMergeJunctionMatch(
	const bool bExpectedExternalJunction, const bool bActualJunction,
	const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage, const TSet<const void*>& OriginalActorIdentities)
{
	if (bActualJunction == bExpectedExternalJunction)
	{
		return true;
	}

	bool bHasOriginalReference = false;
	for (const FPathFinderExternalBlockCoverage& Coverage : ActualCoverage)
	{
		if (OriginalActorIdentities.Contains(Coverage.ActorIdentity))
		{
			bHasOriginalReference = true;
			break;
		}
	}
	return bActualJunction && bHasOriginalReference;
}

bool FPathFinderRouteMaintenance::DoesExternalBlockCoverageUseOnlyExpectedActors(
	const TSet<FPathFinderExternalBlockCoverage>& ExpectedCoverage,
	const TSet<FPathFinderExternalBlockCoverage>& ActualCoverage,
	const TSet<const void*>& IgnoredActorIdentities)
{
	for (const FPathFinderExternalBlockCoverage& ActualEntry : ActualCoverage)
	{
		if (IgnoredActorIdentities.Contains(ActualEntry.ActorIdentity))
		{
			continue;
		}

		bool bActorWasExpected = false;
		for (const FPathFinderExternalBlockCoverage& ExpectedEntry : ExpectedCoverage)
		{
			if (ActualEntry.ActorIdentity == ExpectedEntry.ActorIdentity)
			{
				bActorWasExpected = true;
				break;
			}
		}

		if (!bActorWasExpected)
		{
			return false;
		}
	}

	return true;
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::QueryMerge(
	const AFGVehiclePathNode* const ConnectingNode,
	UClass* const EffectiveHologramClass)
{
	if (ConnectingNode == nullptr)
	{
		return MakeFailure(TEXT("No vehicle path node was selected for merge."));
	}

	const TArray<AFGVehiclePathSegment*>& ArrivingConnections = ConnectingNode->GetArrivingConnections();
	const TArray<AFGVehiclePathSegment*>& LeavingConnections = ConnectingNode->GetLeavingConnections();
	if (ArrivingConnections.Num() != 1 || LeavingConnections.Num() != 1)
	{
		return MakeFailure(TEXT("Merge requires exactly one arriving and one leaving vehicle path segment."));
	}

	const AFGVehiclePathSegment* const FirstSegment = ArrivingConnections[0];
	const AFGVehiclePathSegment* const SecondSegment = LeavingConnections[0];
	if (FirstSegment == nullptr || SecondSegment == nullptr || FirstSegment == SecondSegment
		|| FirstSegment->GetEndNode() != ConnectingNode || SecondSegment->GetStartNode() != ConnectingNode)
	{
		return MakeFailure(TEXT("The selected node does not join one directed pair of vehicle path segments."));
	}

	const bool bFirstOverlapping = FirstSegment->IsJunctionBlock();
	const bool bSecondOverlapping = SecondSegment->IsJunctionBlock();
	if (bFirstOverlapping || bSecondOverlapping)
	{
		TSet<const AFGVehiclePathSegment*> ExternalCounterparts;
		if (!CollectMergeExternalCounterparts(FirstSegment, SecondSegment, ExternalCounterparts) || ExternalCounterparts.IsEmpty())
		{
			return MakeFailure(TEXT("The overlapping section has no bounded, valid external counterpart set to preserve during merge."), EPathFinderRouteMaintenanceStatus::CheckRoute);
		}
	}

	if (FirstSegment->GetClass() != SecondSegment->GetClass()
		|| FirstSegment->GetAllowedVehicleTypes() != SecondSegment->GetAllowedVehicleTypes()
		|| !FMath::IsNearlyEqual(FirstSegment->GetCollisionExtent(), SecondSegment->GetCollisionExtent())
		|| IsLegacySegment(FirstSegment) || IsLegacySegment(SecondSegment))
	{
		return MakeFailure(TEXT("The two vehicle path segments do not have compatible construction settings."));
	}

	UClass* const ResolvedHologramClass = EffectiveHologramClass != nullptr
		? EffectiveHologramClass
		: ResolveEffectiveHologramClass(FirstSegment);
	FPathFinderRouteLengthLimits Limits;
	FString FailureReason;
	if (!TryGetEffectiveLengthLimits(ResolvedHologramClass, Limits, FailureReason))
	{
		return MakeFailure(MoveTemp(FailureReason));
	}

	const USplineComponent* const FirstSpline = FirstSegment->GetSplineComponent();
	const USplineComponent* const SecondSpline = SecondSegment->GetSplineComponent();
	if (FirstSpline == nullptr || SecondSpline == nullptr)
	{
		return MakeFailure(TEXT("A selected vehicle path segment has no spline."));
	}

	const float FirstLength = FirstSpline->GetSplineLength();
	const float SecondLength = SecondSpline->GetSplineLength();
	const float CombinedLength = FirstLength + SecondLength;
	if (!FMath::IsFinite(FirstLength) || !FMath::IsFinite(SecondLength) || !FMath::IsFinite(CombinedLength))
	{
		return MakeFailure(TEXT("The merged vehicle path segment would violate the runtime length limits."));
	}
	const EPathFinderRouteMaintenanceStatus LengthStatus = PathFinder::RouteMaintenance::GetLengthStatus(CombinedLength, CombinedLength, Limits);
	if (LengthStatus != EPathFinderRouteMaintenanceStatus::Rejected)
	{
		return MakeFailure(TEXT("The merged vehicle path segment would violate the runtime length limits."), LengthStatus);
	}

	TArray<FSplinePointData> MergedSplinePoints;
	if (!BuildMergedSplinePoints(FirstSegment, SecondSegment, MergedSplinePoints))
	{
		return MakeFailure(TEXT("The selected segment splines cannot be losslessly combined at their connecting node."));
	}

	return MakeSuccess(nullptr);
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::ExecuteMergeServer(
	AFGVehiclePathNode* const ConnectingNode,
	UClass* const EffectiveHologramClass)
{
	if (ConnectingNode == nullptr || !ConnectingNode->HasAuthority())
	{
		return MakeFailure(TEXT("Route maintenance must execute on the server against a live vehicle path node."));
	}

	const FPathFinderRouteMaintenanceResult QueryResult = QueryMerge(ConnectingNode, EffectiveHologramClass);
	if (!QueryResult.bSucceeded)
	{
		return QueryResult;
	}

	AFGVehiclePathSegment* const FirstSegment = ConnectingNode->GetArrivingConnections()[0];
	AFGVehiclePathSegment* const SecondSegment = ConnectingNode->GetLeavingConnections()[0];
	TSet<const AFGVehiclePathSegment*> OriginalExternalCounterparts;
	if (!CollectMergeExternalCounterparts(FirstSegment, SecondSegment, OriginalExternalCounterparts))
	{
		return MakeFailure(TEXT("The selected vehicle paths or their overlap counterparts are no longer valid for merge."), EPathFinderRouteMaintenanceStatus::CheckRoute);
	}
	TSet<FPathFinderExternalBlockCoverage> OriginalExternalBlockCoverage;
	if (!CollectMergeExternalBlockCoverage(FirstSegment, SecondSegment, nullptr, OriginalExternalBlockCoverage))
	{
		return MakeFailure(TEXT("The selected vehicle paths no longer have a bounded, valid external path-block coverage snapshot."), EPathFinderRouteMaintenanceStatus::CheckRoute);
	}
	TArray<FMergeCounterpartGeometrySnapshot> OriginalExternalCounterpartGeometry;
	if (!CaptureMergeCounterpartGeometrySnapshots(OriginalExternalCounterparts, OriginalExternalCounterpartGeometry))
	{
		return MakeFailure(TEXT("The selected external overlap counterpart geometry is no longer valid for merge."), EPathFinderRouteMaintenanceStatus::CheckRoute);
	}
	if (!HasNoVehiclesOrReservations(FirstSegment) || !HasNoVehiclesOrReservations(SecondSegment))
	{
		return MakeFailure(TEXT("The selected vehicle path segments are occupied or have active or unknown path-block reservations."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
	}
	for (const AFGVehiclePathSegment* const Counterpart : OriginalExternalCounterparts)
	{
		if (!HasNoVehiclesOrReservations(Counterpart))
		{
			return MakeFailure(TEXT("An external overlap counterpart is occupied or has active or unknown path-block reservations."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
		}
	}

	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(ConnectingNode);
	if (VehicleSubsystem == nullptr)
	{
		return MakeFailure(TEXT("The vehicle subsystem is unavailable for route-maintenance validation."));
	}

	const FGuid ConnectingNodeGuid = ConnectingNode->GetPathNodeGUID();
	if (VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(ConnectingNodeGuid) != nullptr)
	{
		return MakeFailure(TEXT("A vehicle path node owned by a docking station cannot be merged."));
	}

	for (const AFGWheeledVehicleIdentifier* VehicleIdentifier : VehicleSubsystem->GetAllVehicles())
	{
		if (VehicleIdentifier != nullptr && VehicleIdentifier->GetVehicleRoute().Contains(ConnectingNodeGuid))
		{
			return MakeFailure(TEXT("A vehicle route still uses the connecting node as a waypoint."));
		}
	}

	TArray<FSplinePointData> MergedSplinePoints;
	if (!BuildMergedSplinePoints(FirstSegment, SecondSegment, MergedSplinePoints))
	{
		return MakeFailure(TEXT("The selected segment splines cannot be losslessly combined at their connecting node."));
	}

	AFGBuildableSubsystem* const BuildableSubsystem = AFGBuildableSubsystem::Get(ConnectingNode->GetWorld());
	if (BuildableSubsystem == nullptr)
	{
		return MakeFailure(TEXT("The buildable subsystem is unavailable for merge construction."));
	}

	FSplitRollbackSnapshot FirstSnapshot;
	FSplitRollbackSnapshot SecondSnapshot;
	if (!CaptureSplitRollbackSnapshot(FirstSegment, FirstSnapshot)
		|| !CaptureSplitRollbackSnapshot(SecondSegment, SecondSnapshot))
	{
		return MakeFailure(TEXT("The selected vehicle path segments cannot be safely snapshotted for merge recovery."));
	}

	const TSubclassOf<AFGBuildable> ReplacementClass(FirstSegment->GetClass());
	AFGBuildable* const DeferredBuildable = BuildableSubsystem->BeginSpawnBuildable(
		ReplacementClass,
		FirstSegment->GetActorTransform());
	AFGVehiclePathSegment* const ReplacementSegment = Cast<AFGVehiclePathSegment>(DeferredBuildable);
	if (ReplacementSegment == nullptr)
	{
		if (DeferredBuildable != nullptr && !DeferredBuildable->Destroy())
		{
			return MakePartialFailure(TEXT("The replacement vehicle path segment had an unexpected class and could not be removed; manual repair is required."));
		}
		return MakePartialFailure(TEXT("The replacement vehicle path segment could not be created; any deferred buildable was removed."));
	}

	ReplacementSegment->SetSplinePointsAndValidatePath(MergedSplinePoints);
	ReplacementSegment->SetNodeConnections(FirstSegment->GetStartNode(), SecondSegment->GetEndNode());
	ReplacementSegment->FinishSpawning(FirstSegment->GetActorTransform());

	UClass* const ResolvedHologramClass = EffectiveHologramClass != nullptr
		? EffectiveHologramClass
		: ResolveEffectiveHologramClass(FirstSegment);
	FPathFinderRouteLengthLimits Limits;
	FString FailureReason;
	const bool bReplacementValid = IsValid(ReplacementSegment);
	const USplineComponent* const ReplacementSpline = bReplacementValid
		? ReplacementSegment->GetSplineComponent()
		: nullptr;
	const bool bLengthLimitsValid = TryGetEffectiveLengthLimits(ResolvedHologramClass, Limits, FailureReason);
	const bool bReplacementLengthFinite = ReplacementSpline != nullptr
		&& FMath::IsFinite(ReplacementSpline->GetSplineLength());
	const float ReplacementLength = bReplacementLengthFinite ? ReplacementSpline->GetSplineLength() : 0.0f;
	const bool bReplacementLengthViolation = bLengthLimitsValid
		&& bReplacementLengthFinite
		&& (ReplacementLength < Limits.MinimumLength || ReplacementLength > Limits.MaximumLength);
	const bool bReplacementValidForMerge = bReplacementValid
		&& bLengthLimitsValid
		&& ReplacementSpline != nullptr
		&& bReplacementLengthFinite
		&& !bReplacementLengthViolation
		&& SplinePointsMatch(ReplacementSpline->GetSplineData(ESplineCoordinateSpace::Local), MergedSplinePoints);
	if (!bReplacementValidForMerge)
	{
		const bool bKnownLengthViolation = bReplacementValid
			&& bLengthLimitsValid
			&& bReplacementLengthFinite
			&& bReplacementLengthViolation;
		const EPathFinderRouteMaintenanceStatus FailureStatus = bKnownLengthViolation
			? PathFinder::RouteMaintenance::GetLengthStatus(ReplacementLength, ReplacementLength, Limits)
			: EPathFinderRouteMaintenanceStatus::CheckRoute;
		const FString InitializedFailureReason = FailureReason.IsEmpty()
			? (bKnownLengthViolation
				? TEXT("The initialized replacement segment violates the runtime length limits.")
				: TEXT("The initialized replacement segment failed runtime validation."))
			: MoveTemp(FailureReason);
		if (bReplacementValid && !ReplacementSegment->Destroy())
		{
			return MakePartialFailure(FString::Printf(
				TEXT("%s The initialized replacement could not be removed; manual repair is required."),
				*InitializedFailureReason));
		}
		if (!bReplacementValid)
		{
			return MakePartialFailure(InitializedFailureReason);
		}
		return MakePartialFailure(FString::Printf(
			TEXT("%s The initialized replacement was removed before merge commit."),
			*InitializedFailureReason),
			FailureStatus);
	}

	if (ReplacementSegment->GetStartNode() != FirstSegment->GetStartNode()
		|| ReplacementSegment->GetEndNode() != SecondSegment->GetEndNode())
	{
		if (!ReplacementSegment->Destroy())
		{
			return MakePartialFailure(TEXT("The replacement segment did not preserve endpoint connections and could not be removed; manual repair is required."));
		}
		return MakePartialFailure(TEXT("The replacement segment did not preserve endpoint connections and was removed before merge commit."));
	}

	const TSet<const void*> StagedOriginalActorIdentities{ FirstSegment, SecondSegment };
	TSet<const AFGVehiclePathSegment*> ReplacementExternalCounterparts;
	const bool bCounterpartSetPreserved = CollectMergeExternalCounterparts(
		ReplacementSegment,
		nullptr,
		ReplacementExternalCounterparts,
		nullptr,
		&StagedOriginalActorIdentities)
		&& DoMergeCounterpartSetsMatch(OriginalExternalCounterparts, ReplacementExternalCounterparts);
	TSet<FPathFinderExternalBlockCoverage> ReplacementExternalBlockCoverage;
	const bool bReplacementExternalBlockCoveragePreserved = CollectMergeExternalBlockCoverage(
		ReplacementSegment,
		nullptr,
		nullptr,
		ReplacementExternalBlockCoverage)
		&& DoesExternalBlockCoverageContain(OriginalExternalBlockCoverage, ReplacementExternalBlockCoverage)
		&& DoesExternalBlockCoverageUseOnlyExpectedActors(OriginalExternalBlockCoverage, ReplacementExternalBlockCoverage, StagedOriginalActorIdentities)
		&& HasReciprocalReplacementBlockReferences(ReplacementSegment);
	TSet<const AFGVehiclePathSegment*> LiveOriginalExternalCounterparts;
	const bool bOriginalLinksUnchanged = CollectMergeExternalCounterparts(
		FirstSegment,
		SecondSegment,
		LiveOriginalExternalCounterparts,
		ReplacementSegment)
		&& DoMergeCounterpartSetsMatch(OriginalExternalCounterparts, LiveOriginalExternalCounterparts);
	TSet<FPathFinderExternalBlockCoverage> LiveOriginalExternalBlockCoverage;
	const bool bOriginalExternalBlockCoverageUnchanged = CollectMergeExternalBlockCoverage(
		FirstSegment,
		SecondSegment,
		ReplacementSegment,
		LiveOriginalExternalBlockCoverage)
		&& OriginalExternalBlockCoverage.Num() == LiveOriginalExternalBlockCoverage.Num()
		&& DoesExternalBlockCoverageContain(OriginalExternalBlockCoverage, LiveOriginalExternalBlockCoverage);
	const bool bCounterpartGeometryUnchanged = DoMergeCounterpartGeometrySnapshotsMatch(OriginalExternalCounterpartGeometry);
	const bool bExpectedJunctionFlag = !OriginalExternalCounterparts.IsEmpty();
	const bool bStagedJunctionMatches = DoesStagedMergeJunctionMatch(
		bExpectedJunctionFlag, ReplacementSegment->IsJunctionBlock(), ReplacementExternalBlockCoverage, StagedOriginalActorIdentities);
	const FString StagingPredicateDetail = FString::Printf(
		TEXT("bCounterpartSetPreserved=%d expectedCounterparts=[%s] actualCounterparts=[%s] missingCounterparts=[%s] unexpectedCounterparts=[%s] bReplacementExternalBlockCoveragePreserved=%d expectedCoverage=[%s] actualCoverage=[%s] bOriginalLinksUnchanged=%d bOriginalExternalBlockCoverageUnchanged=%d bCounterpartGeometryUnchanged=%d expectedJunction=%d actualJunction=%d"),
		bCounterpartSetPreserved ? 1 : 0, *DescribeMergeCounterpartSet(OriginalExternalCounterparts),
		*DescribeMergeCounterpartSet(ReplacementExternalCounterparts),
		*DescribeMergeCounterpartDifference(OriginalExternalCounterparts, ReplacementExternalCounterparts, true),
		*DescribeMergeCounterpartDifference(OriginalExternalCounterparts, ReplacementExternalCounterparts, false),
		bReplacementExternalBlockCoveragePreserved ? 1 : 0,
		*DescribeMergeBlockCoverage(OriginalExternalBlockCoverage), *DescribeMergeBlockCoverage(ReplacementExternalBlockCoverage),
		bOriginalLinksUnchanged ? 1 : 0, bOriginalExternalBlockCoverageUnchanged ? 1 : 0,
		bCounterpartGeometryUnchanged ? 1 : 0, bExpectedJunctionFlag ? 1 : 0,
		ReplacementSegment->IsJunctionBlock() ? 1 : 0);
	if (!bCounterpartSetPreserved || !bReplacementExternalBlockCoveragePreserved
		|| !bOriginalLinksUnchanged || !bOriginalExternalBlockCoverageUnchanged || !bCounterpartGeometryUnchanged
		|| !bStagedJunctionMatches)
	{
		if (!ReplacementSegment->Destroy())
		{
			FPathFinderRouteMaintenanceResult Failure = MakePartialFailure(TEXT("The replacement did not preserve stable external overlap topology or counterpart geometry and could not be removed; manual repair is required."));
			Failure.DiagnosticPhase = TEXT("merge.staging-validation");
			Failure.DiagnosticDetails = StagingPredicateDetail + TEXT(" cleanup=destroy-failed");
			return Failure;
		}
		FPathFinderRouteMaintenanceResult Failure = MakePartialFailure(TEXT("External overlap topology or counterpart geometry changed during staging; the replacement was removed before merge commit."), EPathFinderRouteMaintenanceStatus::CheckRoute);
		Failure.DiagnosticPhase = TEXT("merge.staging-validation");
		Failure.DiagnosticDetails = StagingPredicateDetail + TEXT(" cleanup=destroyed");
		return Failure;
	}

	if (!HasNoVehiclesOrReservations(FirstSegment)
		|| !HasNoVehiclesOrReservations(SecondSegment)
		|| !HasNoVehiclesOrReservations(ReplacementSegment))
	{
		if (!ReplacementSegment->Destroy())
		{
			return MakePartialFailure(TEXT("Merge contention changed before commit and the replacement could not be removed; manual repair is required."));
		}
		return MakePartialFailure(TEXT("Merge contention changed before commit; the replacement was removed and the originals were preserved."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
	}
	for (const AFGVehiclePathSegment* const Counterpart : OriginalExternalCounterparts)
	{
		if (!HasNoVehiclesOrReservations(Counterpart))
		{
			if (!ReplacementSegment->Destroy())
			{
				return MakePartialFailure(TEXT("External overlap contention changed before commit and the replacement could not be removed; manual repair is required."));
			}
			return MakePartialFailure(TEXT("External overlap contention changed before commit; the replacement was removed and the originals were preserved."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
		}
	}
	if (!FirstSegment->Destroy())
	{
		return RollbackMergeAfterPartialCommit(
			FirstSnapshot,
			SecondSnapshot,
			ReplacementSegment,
			false,
			false,
			TEXT("The first original segment refused deletion during merge commit."));
	}
	if (!SecondSegment->Destroy())
	{
		return RollbackMergeAfterPartialCommit(
			FirstSnapshot,
			SecondSnapshot,
			ReplacementSegment,
			true,
			false,
			TEXT("The second original segment refused deletion during merge commit."));
	}
	TSet<const AFGVehiclePathSegment*> CommittedCounterparts;
	TSet<FPathFinderExternalBlockCoverage> CommittedCoverage;
	const TSet<const AFGVehiclePathSegment*> RemovedOriginalActors{ FirstSegment, SecondSegment };
	if (!IsValid(ReplacementSegment)
		|| ReplacementSegment->IsJunctionBlock() != bExpectedJunctionFlag
		|| !CollectMergeExternalCounterparts(ReplacementSegment, nullptr, CommittedCounterparts)
		|| !DoMergeCounterpartSetsMatch(OriginalExternalCounterparts, CommittedCounterparts)
		|| !CollectMergeExternalBlockCoverage(ReplacementSegment, nullptr, nullptr, CommittedCoverage)
		|| !DoesExternalBlockCoverageContain(OriginalExternalBlockCoverage, CommittedCoverage)
		|| !DoesExternalBlockCoverageUseOnlyExpectedActors(OriginalExternalBlockCoverage, CommittedCoverage)
		|| !HasReciprocalReplacementBlockReferences(ReplacementSegment)
		|| !HasReciprocalSplitBlockReferences(OriginalExternalBlockCoverage, ReplacementSegment, nullptr)
		|| !HasNoStaleSplitBlockReferences(ReplacementSegment, nullptr, OriginalExternalCounterparts, RemovedOriginalActors)
		|| !DoMergeCounterpartGeometrySnapshotsMatch(OriginalExternalCounterpartGeometry))
	{
		return RollbackMergeAfterPartialCommit(FirstSnapshot, SecondSnapshot, ReplacementSegment, true, true,
			TEXT("The committed replacement did not preserve external overlap topology."));
	}
	if (!ConnectingNode->GetArrivingConnections().IsEmpty() || !ConnectingNode->GetLeavingConnections().IsEmpty())
	{
		return RollbackMergeAfterPartialCommit(
			FirstSnapshot,
			SecondSnapshot,
			ReplacementSegment,
			true,
			true,
			TEXT("The connecting node still has residual connections and was left intact."));
	}
	if (!ConnectingNode->Destroy())
	{
		return RollbackMergeAfterPartialCommit(
			FirstSnapshot,
			SecondSnapshot,
			ReplacementSegment,
			true,
			true,
			TEXT("The orphaned connecting node refused deletion during merge commit."));
	}
	return MakeSuccess(nullptr, ReplacementSegment);
}

namespace PathFinder::RouteMaintenance
{
	static bool IsCompatibleTransfer(const AFGVehiclePathSegment* Left, const AFGVehiclePathSegment* Right)
	{
		return Left != nullptr && Right != nullptr
			&& Left->GetClass() == Right->GetClass()
			&& Left->GetAllowedVehicleTypes() == Right->GetAllowedVehicleTypes()
			&& FMath::IsNearlyEqual(Left->GetCollisionExtent(), Right->GetCollisionExtent())
			&& !IsLegacySegment(Left) && !IsLegacySegment(Right);
	}

	static bool CollectExternalCounterparts(
		const AFGVehiclePathSegment* Segment,
		TSet<const AFGVehiclePathSegment*>& OutActors)
	{
		if (Segment == nullptr)
		{
			return false;
		}
		for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
		{
			for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
			{
				const AFGVehiclePathSegment* const Counterpart = Reference.Segment;
				if (Counterpart == nullptr || !Counterpart->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
				{
					return false;
				}
				OutActors.Add(Counterpart);
			}
		}
		return true;
	}

	static void RemoveInternalActors(TSet<const AFGVehiclePathSegment*>& Actors, const TSet<const AFGVehiclePathSegment*>& InternalActors);

	static FPathFinderRouteMaintenanceResult RevalidateMinimizeExternalCounterparts(
		const AFGVehiclePathSegment* SplitSegment,
		const TSet<const AFGVehiclePathSegment*>& SafetyExcludedActors)
	{
		TSet<const AFGVehiclePathSegment*> ExternalCounterparts;
		if (!CollectExternalCounterparts(SplitSegment, ExternalCounterparts))
		{
			return MakeFailure(TEXT("The overlap changed before the split could be applied."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
		}
		// Geometry may exclude adjacent route actors when it derives the contact interval,
		// but safety must still inspect every overlapping actor other than this split target.
		RemoveInternalActors(ExternalCounterparts, SafetyExcludedActors);
		if (ExternalCounterparts.IsEmpty())
		{
			return MakeFailure(TEXT("The split no longer has an external overlap counterpart."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
		}
		if (ExternalCounterparts.Num() > MaxMinimizeCounterparts)
		{
			return MakeFailure(TEXT("The split exceeds the bounded minimization counterpart work budget."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
		}

		for (const AFGVehiclePathSegment* Counterpart : ExternalCounterparts)
		{
			if (Counterpart == nullptr || !Counterpart->HasAuthority())
			{
				return MakeFailure(TEXT("An overlapping route changed before the split could be applied."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
			}
			if (!Counterpart->GetVehicles().IsEmpty())
			{
				return MakeFailure(TEXT("An overlapping route is occupied by a vehicle."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
			}
			for (int32 PathBlockIndex = 0; PathBlockIndex < Counterpart->GetVehiclePathBlocks().Num(); ++PathBlockIndex)
			{
				if (!Counterpart->CanCreateExclusiveBlockReservation_ThreadSafe(PathBlockIndex))
				{
					return MakeFailure(TEXT("An overlapping route has an active or unknown path-block reservation."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
				}
			}
		}
		return MakeSuccess(nullptr);
	}

	static void RemoveInternalActors(TSet<const AFGVehiclePathSegment*>& Actors, const TSet<const AFGVehiclePathSegment*>& InternalActors)
	{
		for (const AFGVehiclePathSegment* Internal : InternalActors)
		{
			Actors.Remove(Internal);
		}
	}

	static bool ReadRuntimeOverlapVehicleSpacing(const AFGVehiclePathSegment* const Segment, float& OutSpacing)
	{
		OutSpacing = 0.0f;
		const FFloatProperty* const SpacingProperty = Segment == nullptr
			? nullptr
			: FindFProperty<FFloatProperty>(Segment->GetClass(), TEXT("mPathOverlapVehicleSpacing"));
		if (SpacingProperty == nullptr)
		{
			return false;
		}
		OutSpacing = SpacingProperty->GetPropertyValue_InContainer(Segment);
		return FMath::IsFinite(OutSpacing) && OutSpacing >= 0.0f;
	}

	static bool TryGetBoundedSplineSampleCount(const USplineComponent* const Spline, int32& OutSampleCount)
	{
		OutSampleCount = 0;
		const float Length = Spline != nullptr ? Spline->GetSplineLength() : 0.0f;
		if (!FMath::IsFinite(Length) || Length <= 0.0f)
		{
			return false;
		}
		// One-metre samples bound the chord approximation. The click transaction refuses paths
		// that exceed this fixed work budget instead of degrading to a coarser collision guess.
		const int32 SegmentCount = FMath::CeilToInt(Length / 100.0f);
		if (SegmentCount < 1 || SegmentCount > 256)
		{
			return false;
		}
		OutSampleCount = SegmentCount + 1;
		return true;
	}

	static bool BuildBoundedWorldSplineSamples(
		const USplineComponent* const Spline,
		TArray<FPathFinderMinimizeSplineSample>& OutSamples)
	{
		OutSamples.Reset();
		int32 SampleCount = 0;
		if (!TryGetBoundedSplineSampleCount(Spline, SampleCount))
		{
			return false;
		}
		const float Length = Spline->GetSplineLength();
		const int32 SegmentCount = SampleCount - 1;
		OutSamples.Reserve(SampleCount);
		for (int32 Index = 0; Index < SampleCount; ++Index)
		{
			const float Distance = Length * static_cast<float>(Index) / static_cast<float>(SegmentCount);
			const FVector Location = Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
			if (!FMath::IsFinite(Distance) || Location.ContainsNaN())
			{
				OutSamples.Reset();
				return false;
			}
			OutSamples.Add({ Location, Distance });
		}
		return true;
	}

	static bool GetLargestAllowedVehicleExtents(const AFGVehiclePathSegment* const Segment, FVector& OutExtents)
	{
		OutExtents = FVector::ZeroVector;
		if (Segment == nullptr)
		{
			return false;
		}
		OutExtents = Segment->CalculateLargestAllowedVehicleExtents().GetAbs();
		return !OutExtents.ContainsNaN() && FMath::IsFinite(OutExtents.SizeSquared()) && OutExtents.SizeSquared() > KINDA_SMALL_NUMBER;
	}

	static void ToWorldPoints(const AFGVehiclePathSegment* Segment, const TArray<FSplinePointData>& Local, TArray<FSplinePointData>& OutWorld)
	{
		OutWorld.Reset(Local.Num());
		const FTransform Transform = Segment->GetActorTransform();
		for (const FSplinePointData& LocalPoint : Local)
		{
			FSplinePointData WorldPoint = LocalPoint;
			WorldPoint.Location = Transform.TransformPosition(LocalPoint.Location);
			WorldPoint.ArriveTangent = Transform.TransformVectorNoScale(LocalPoint.ArriveTangent);
			WorldPoint.LeaveTangent = Transform.TransformVectorNoScale(LocalPoint.LeaveTangent);
			OutWorld.Add(WorldPoint);
		}
	}

	static AFGVehiclePathSegment* StageReplacement(
		AFGBuildableSubsystem* BuildableSubsystem,
		AFGVehiclePathSegment* Prototype,
		AFGVehiclePathNode* StartNode,
		AFGVehiclePathNode* EndNode,
		const TArray<FSplinePointData>& LocalPoints,
		TArray<AFGBuildable*>& OutStagedBuildables)
	{
		if (BuildableSubsystem == nullptr || Prototype == nullptr || StartNode == nullptr || EndNode == nullptr || LocalPoints.Num() < 2)
		{
			return nullptr;
		}
		AFGBuildable* const Deferred = BuildableSubsystem->BeginSpawnBuildable(Prototype->GetClass(), Prototype->GetActorTransform());
		if (Deferred != nullptr) { OutStagedBuildables.Add(Deferred); }
		AFGVehiclePathSegment* const Replacement = Cast<AFGVehiclePathSegment>(Deferred);
		if (Replacement == nullptr)
		{
			return nullptr;
		}
		Replacement->SetSplinePointsAndValidatePath(LocalPoints);
		Replacement->SetNodeConnections(StartNode, EndNode);
		Replacement->FinishSpawning(Prototype->GetActorTransform());
		const USplineComponent* const Spline = Replacement->GetSplineComponent();
		if (Replacement->GetStartNode() != StartNode || Replacement->GetEndNode() != EndNode || Spline == nullptr
			|| !SplinePointsMatch(Spline->GetSplineData(ESplineCoordinateSpace::Local), LocalPoints))
		{
			return nullptr;
		}
		return Replacement;
	}

	static bool HasValidRuntimeLength(const AFGVehiclePathSegment* const Segment, const FPathFinderRouteLengthLimits& Limits)
	{
		const USplineComponent* const Spline = Segment != nullptr ? Segment->GetSplineComponent() : nullptr;
		if (Spline == nullptr)
		{
			return false;
		}
		const float Length = Spline->GetSplineLength();
		return Limits.IsValid() && FMath::IsFinite(Length) && Length >= Limits.MinimumLength && Length <= Limits.MaximumLength;
	}
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::QueryMinimizeGeometry(
	const AFGVehiclePathSegment* const Segment, UClass* const EffectiveHologramClass)
{
	using namespace PathFinder::RouteMaintenance;
	if (Segment == nullptr || !Segment->IsJunctionBlock() || IsLegacySegment(Segment))
	{
		return MakeFailure(TEXT("The selected route is not an eligible overlapping vehicle-path segment."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	const USplineComponent* const PreviewSpline = Segment->GetSplineComponent();
	if (PreviewSpline == nullptr || !FMath::IsFinite(PreviewSpline->GetSplineLength()) || PreviewSpline->GetSplineLength() <= 0.0f)
	{
		return MakeFailure(TEXT("The selected overlapping route has no valid finite spline."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	// Target acquisition runs every tick. Full block-envelope and CDO planning is deliberately deferred to the server click transaction.
	return MakeSuccess();
}

bool FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(
	const float GreenLength,
	const TArray<FPathFinderMinimizeContactInterval>& ContactIntervals,
	const FPathFinderRouteLengthLimits& Limits,
	TArray<float>& OutSplitDistances)
{
	OutSplitDistances.Reset();
	if (!Limits.IsValid() || !FMath::IsFinite(GreenLength) || GreenLength < Limits.MinimumLength
		|| ContactIntervals.IsEmpty() || ContactIntervals.Num() > MaxMinimizeContactIntervals)
	{
		return false;
	}

	TArray<FPathFinderMinimizeContactInterval> CanonicalIntervals = ContactIntervals;
	CanonicalIntervals.Sort([](const FPathFinderMinimizeContactInterval& Left, const FPathFinderMinimizeContactInterval& Right)
	{
		return Left.StartDistance < Right.StartDistance;
	});
	TArray<FPathFinderMinimizeContactInterval> UnionIntervals;
	UnionIntervals.Reserve(CanonicalIntervals.Num());
	for (const FPathFinderMinimizeContactInterval& Interval : CanonicalIntervals)
	{
		if (!FMath::IsFinite(Interval.StartDistance) || !FMath::IsFinite(Interval.EndDistance)
			|| Interval.StartDistance < 0.0f || Interval.EndDistance < Interval.StartDistance || Interval.EndDistance > GreenLength)
		{
			return false;
		}
		if (UnionIntervals.IsEmpty() || Interval.StartDistance > UnionIntervals.Last().EndDistance + MinimizeContactMergeToleranceCm)
		{
			UnionIntervals.Add(Interval);
		}
		else
		{
			UnionIntervals.Last().EndDistance = FMath::Max(UnionIntervals.Last().EndDistance, Interval.EndDistance);
		}
	}
	TArray<float> Boundaries;
	Boundaries.Reserve(UnionIntervals.Num() * 2 + 2);
	Boundaries.Add(0.0f);
	for (const FPathFinderMinimizeContactInterval& Interval : UnionIntervals)
	{
		if (Interval.EndDistance <= Interval.StartDistance + KINDA_SMALL_NUMBER)
		{
			continue;
		}
		if (Interval.StartDistance > KINDA_SMALL_NUMBER && Interval.StartDistance < GreenLength - KINDA_SMALL_NUMBER)
		{
			Boundaries.Add(Interval.StartDistance);
		}
		if (Interval.EndDistance > KINDA_SMALL_NUMBER && Interval.EndDistance < GreenLength - KINDA_SMALL_NUMBER)
		{
			Boundaries.Add(Interval.EndDistance);
		}
	}
	Boundaries.Add(GreenLength);
	Boundaries.Sort();
	for (int32 Index = Boundaries.Num() - 2; Index >= 1; --Index)
	{
		if (FMath::IsNearlyEqual(Boundaries[Index], Boundaries[Index + 1], KINDA_SMALL_NUMBER))
		{
			Boundaries.RemoveAt(Index + 1);
		}
	}
	if (Boundaries.Num() < 3 || Boundaries.Num() - 2 > MaxMinimizePartitionCuts)
	{
		return false;
	}

	TArray<int32> BestPredecessor;
	TArray<int32> BestCutCount;
	BestPredecessor.Init(INDEX_NONE, Boundaries.Num());
	BestCutCount.Init(TNumericLimits<int32>::Lowest(), Boundaries.Num());
	BestCutCount[0] = 0;
	for (int32 EndIndex = 1; EndIndex < Boundaries.Num(); ++EndIndex)
	{
		for (int32 StartIndex = 0; StartIndex < EndIndex; ++StartIndex)
		{
			const float SectionLength = Boundaries[EndIndex] - Boundaries[StartIndex];
			if (BestCutCount[StartIndex] == TNumericLimits<int32>::Lowest()
				|| SectionLength < Limits.MinimumLength || SectionLength > Limits.MaximumLength)
			{
				continue;
			}
			const int32 CandidateCutCount = BestCutCount[StartIndex] + (EndIndex + 1 < Boundaries.Num() ? 1 : 0);
			if (CandidateCutCount > BestCutCount[EndIndex]
				|| (CandidateCutCount == BestCutCount[EndIndex] && (BestPredecessor[EndIndex] == INDEX_NONE || StartIndex < BestPredecessor[EndIndex])))
			{
				BestCutCount[EndIndex] = CandidateCutCount;
				BestPredecessor[EndIndex] = StartIndex;
			}
		}
	}
	if (BestPredecessor.Last() == INDEX_NONE || BestCutCount.Last() <= 0 || BestCutCount.Last() > MaxMinimizePartitionCuts)
	{
		return false;
	}
	for (int32 Index = Boundaries.Num() - 1; BestPredecessor[Index] > 0; Index = BestPredecessor[Index])
	{
		OutSplitDistances.Add(Boundaries[BestPredecessor[Index]]);
	}
	OutSplitDistances.Sort();
	return OutSplitDistances.Num() > 0;
}

bool FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(
	const float GreenLength,
	const float OverlapStart,
	const float OverlapEnd,
	const FPathFinderRouteLengthLimits& Limits,
	TArray<float>& OutSplitDistances)
{
	return PlanMinimizePartitionCuts(GreenLength, { { OverlapStart, OverlapEnd } }, Limits, OutSplitDistances);
}

bool FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
	const TArray<FPathFinderMinimizeSplineSample>& GreenSamples,
	const TArray<TArray<FPathFinderMinimizeSplineSample>>& CounterpartSamples,
	const FVector& GreenVehicleExtents,
	const TArray<FVector>& CounterpartVehicleExtents,
	const float GreenOverlapVehicleSpacing,
	const TArray<float>& CounterpartOverlapVehicleSpacings,
	TArray<FPathFinderMinimizeContactInterval>& OutIntervals)
{
	OutIntervals.Reset();
	if (GreenSamples.Num() < 2 || CounterpartSamples.Num() == 0
		|| CounterpartSamples.Num() != CounterpartVehicleExtents.Num()
		|| GreenVehicleExtents.ContainsNaN() || !FMath::IsFinite(GreenVehicleExtents.SizeSquared())
		|| GreenVehicleExtents.SizeSquared() <= KINDA_SMALL_NUMBER
		|| !FMath::IsFinite(GreenOverlapVehicleSpacing) || GreenOverlapVehicleSpacing < 0.0f
		|| CounterpartSamples.Num() != CounterpartVehicleExtents.Num()
		|| CounterpartSamples.Num() != CounterpartOverlapVehicleSpacings.Num())
	{
		return false;
	}
	TArray<int32> CounterpartSampleCounts;
	CounterpartSampleCounts.Reserve(CounterpartSamples.Num());
	for (const TArray<FPathFinderMinimizeSplineSample>& Counterpart : CounterpartSamples)
	{
		CounterpartSampleCounts.Add(Counterpart.Num());
	}
	if (!ValidateMinimizeGeometryWorkBudget(GreenSamples.Num(), CounterpartSampleCounts))
	{
		return false;
	}

	auto HasValidSamples = [](const TArray<FPathFinderMinimizeSplineSample>& Samples)
	{
		if (Samples.Num() < 2)
		{
			return false;
		}
		for (int32 Index = 0; Index < Samples.Num(); ++Index)
		{
			if (Samples[Index].Location.ContainsNaN() || !FMath::IsFinite(Samples[Index].DistanceAlongSpline)
				|| (Index > 0 && Samples[Index].DistanceAlongSpline <= Samples[Index - 1].DistanceAlongSpline))
			{
				return false;
			}
		}
		return true;
	};

	if (!HasValidSamples(GreenSamples))
	{
		return false;
	}

	struct FMinimizeSweptFootprint
	{
		FVector Center = FVector::ZeroVector;
		FVector Axes[3];
		FVector HalfExtents = FVector::ZeroVector;
	};

	// This is a bounded broad-phase approximation, not the native overlap formula. Each
	// spline chord becomes a vehicle-aligned OBB. Sag padding derives from the sampled
	// arc/chord difference, so straight sections receive no full-arc inflation. SAT keeps
	// its KINDA_SMALL_NUMBER touching tolerance for numerically adjacent OBBs; native validation remains authoritative.
	auto BuildSweptFootprint = [](const FPathFinderMinimizeSplineSample& Start,
		const FPathFinderMinimizeSplineSample& End, const FVector& VehicleExtents,
		const float OverlapVehicleSpacing, FMinimizeSweptFootprint& OutFootprint)
	{
		if (Start.Location.ContainsNaN() || End.Location.ContainsNaN()
			|| !FMath::IsFinite(Start.DistanceAlongSpline) || !FMath::IsFinite(End.DistanceAlongSpline)
			|| !FMath::IsFinite(OverlapVehicleSpacing) || OverlapVehicleSpacing < 0.0f)
		{
			return false;
		}
		const FVector SafeVehicleExtents = VehicleExtents.GetAbs();
		if (SafeVehicleExtents.ContainsNaN() || !FMath::IsFinite(SafeVehicleExtents.SizeSquared())
			|| SafeVehicleExtents.SizeSquared() <= KINDA_SMALL_NUMBER)
		{
			return false;
		}
		const FVector Chord = End.Location - Start.Location;
		const float ChordLength = Chord.Size();
		const float ArcLength = End.DistanceAlongSpline - Start.DistanceAlongSpline;
		if (!FMath::IsFinite(ChordLength) || !FMath::IsFinite(ArcLength) || ArcLength <= 0.0f)
		{
			return false;
		}
		const float HalfChord = ChordLength * 0.5f;
		const float SagPadding = FMath::Sqrt(FMath::Max(0.0f, ArcLength * ArcLength - ChordLength * ChordLength)) * 0.5f;
		const float Padding = OverlapVehicleSpacing + SagPadding;
		OutFootprint.Center = (Start.Location + End.Location) * 0.5f;
		if (ChordLength <= KINDA_SMALL_NUMBER)
		{
			// A zero chord has no stable path frame. Keep a conservative candidate for native validation.
			OutFootprint.Axes[0] = FVector::ForwardVector;
			OutFootprint.Axes[1] = FVector::RightVector;
			OutFootprint.Axes[2] = FVector::UpVector;
			OutFootprint.HalfExtents = SafeVehicleExtents + FVector(ArcLength * 0.5f + Padding);
		}
		else
		{
			const FVector Forward = Chord / ChordLength;
			FVector Right = FVector::CrossProduct(FVector::UpVector, Forward);
			if (!Right.Normalize())
			{
				Right = FVector::CrossProduct(FVector::RightVector, Forward);
				if (!Right.Normalize())
				{
					return false;
				}
			}
			FVector Up = FVector::CrossProduct(Forward, Right);
			if (!Up.Normalize())
			{
				return false;
			}
			OutFootprint.Axes[0] = Forward;
			OutFootprint.Axes[1] = Right;
			OutFootprint.Axes[2] = Up;
			OutFootprint.HalfExtents = SafeVehicleExtents + FVector(Padding);
			OutFootprint.HalfExtents.X += HalfChord;
		}
		return !OutFootprint.Center.ContainsNaN() && !OutFootprint.HalfExtents.ContainsNaN()
			&& FMath::IsFinite(OutFootprint.Center.SizeSquared()) && FMath::IsFinite(OutFootprint.HalfExtents.SizeSquared());
	};

	auto FootprintsOverlap = [](const FMinimizeSweptFootprint& First, const FMinimizeSweptFootprint& Second)
	{
		const FVector CenterDelta = Second.Center - First.Center;
		auto SeparatesOnAxis = [&First, &Second, &CenterDelta](const FVector& CandidateAxis)
		{
			const float AxisLengthSquared = CandidateAxis.SizeSquared();
			if (!FMath::IsFinite(AxisLengthSquared) || AxisLengthSquared <= KINDA_SMALL_NUMBER)
			{
				return false;
			}
			const FVector Axis = CandidateAxis / FMath::Sqrt(AxisLengthSquared);
			float FirstRadius = 0.0f;
			float SecondRadius = 0.0f;
			for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
			{
				FirstRadius += First.HalfExtents[AxisIndex] * FMath::Abs(FVector::DotProduct(First.Axes[AxisIndex], Axis));
				SecondRadius += Second.HalfExtents[AxisIndex] * FMath::Abs(FVector::DotProduct(Second.Axes[AxisIndex], Axis));
			}
			return FMath::Abs(FVector::DotProduct(CenterDelta, Axis)) > FirstRadius + SecondRadius;
		};
		for (int32 FirstAxisIndex = 0; FirstAxisIndex < 3; ++FirstAxisIndex)
		{
			if (SeparatesOnAxis(First.Axes[FirstAxisIndex]) || SeparatesOnAxis(Second.Axes[FirstAxisIndex]))
			{
				return false;
			}
		}
		for (int32 FirstAxisIndex = 0; FirstAxisIndex < 3; ++FirstAxisIndex)
		{
			for (int32 SecondAxisIndex = 0; SecondAxisIndex < 3; ++SecondAxisIndex)
			{
				if (SeparatesOnAxis(FVector::CrossProduct(First.Axes[FirstAxisIndex], Second.Axes[SecondAxisIndex])))
				{
					return false;
				}
			}
		}
		return true;
	};
	// A swept green chord is only a broad-phase candidate. Resolve its time interval against
	// the counterpart sweep so the reported envelope does not automatically consume either
	// sampled chord endpoint. The green footprint keeps its vehicle, spacing, and sag padding;
	// only the chord-length sweep allowance is removed while the center moves continuously.
	auto FindContinuousGreenContact = [](const FMinimizeSweptFootprint& GreenSwept,
		const FPathFinderMinimizeSplineSample& GreenStart, const FPathFinderMinimizeSplineSample& GreenEnd,
		const FMinimizeSweptFootprint& CounterpartSwept, float& OutStartParameter, float& OutEndParameter)
	{
		const FVector GreenMotion = GreenEnd.Location - GreenStart.Location;
		const float GreenChordLength = GreenMotion.Size();
		if (!FMath::IsFinite(GreenChordLength) || GreenChordLength <= KINDA_SMALL_NUMBER)
		{
			return false;
		}

		FMinimizeSweptFootprint GreenPlaced = GreenSwept;
		GreenPlaced.HalfExtents.X = FMath::Max(0.0f, GreenPlaced.HalfExtents.X - GreenChordLength * 0.5f);
		OutStartParameter = 0.0f;
		OutEndParameter = 1.0f;
		auto IntersectAxis = [&GreenPlaced, &CounterpartSwept, &GreenMotion, &GreenStart,
			&OutStartParameter, &OutEndParameter](const FVector& CandidateAxis)
		{
			const float AxisLengthSquared = CandidateAxis.SizeSquared();
			if (!FMath::IsFinite(AxisLengthSquared) || AxisLengthSquared <= KINDA_SMALL_NUMBER)
			{
				return true;
			}
			const FVector Axis = CandidateAxis / FMath::Sqrt(AxisLengthSquared);
			float GreenRadius = 0.0f;
			float CounterpartRadius = 0.0f;
			for (int32 AxisIndex = 0; AxisIndex < 3; ++AxisIndex)
			{
				GreenRadius += GreenPlaced.HalfExtents[AxisIndex] * FMath::Abs(FVector::DotProduct(GreenPlaced.Axes[AxisIndex], Axis));
				CounterpartRadius += CounterpartSwept.HalfExtents[AxisIndex] * FMath::Abs(FVector::DotProduct(CounterpartSwept.Axes[AxisIndex], Axis));
			}
			const float Radius = GreenRadius + CounterpartRadius;
			const float ProjectionAtStart = FVector::DotProduct(CounterpartSwept.Center - GreenStart.Location, Axis);
			const float ProjectionVelocity = -FVector::DotProduct(GreenMotion, Axis);
			if (!FMath::IsFinite(Radius) || !FMath::IsFinite(ProjectionAtStart) || !FMath::IsFinite(ProjectionVelocity))
			{
				return false;
			}
			if (FMath::Abs(ProjectionVelocity) <= KINDA_SMALL_NUMBER)
			{
				return FMath::Abs(ProjectionAtStart) <= Radius;
			}
			const float FirstParameter = (-Radius - ProjectionAtStart) / ProjectionVelocity;
			const float SecondParameter = (Radius - ProjectionAtStart) / ProjectionVelocity;
			OutStartParameter = FMath::Max(OutStartParameter, FMath::Min(FirstParameter, SecondParameter));
			OutEndParameter = FMath::Min(OutEndParameter, FMath::Max(FirstParameter, SecondParameter));
			return OutEndParameter >= OutStartParameter;
		};

		for (int32 GreenAxisIndex = 0; GreenAxisIndex < 3; ++GreenAxisIndex)
		{
			if (!IntersectAxis(GreenPlaced.Axes[GreenAxisIndex]) || !IntersectAxis(CounterpartSwept.Axes[GreenAxisIndex]))
			{
				return false;
			}
		}
		for (int32 GreenAxisIndex = 0; GreenAxisIndex < 3; ++GreenAxisIndex)
		{
			for (int32 CounterpartAxisIndex = 0; CounterpartAxisIndex < 3; ++CounterpartAxisIndex)
			{
				if (!IntersectAxis(FVector::CrossProduct(GreenPlaced.Axes[GreenAxisIndex], CounterpartSwept.Axes[CounterpartAxisIndex])))
				{
					return false;
				}
			}
		}
		OutStartParameter = FMath::Clamp(OutStartParameter, 0.0f, 1.0f);
		OutEndParameter = FMath::Clamp(OutEndParameter, 0.0f, 1.0f);
		// SAT contact is a closed interval: endpoint tangency remains a conservative broad-phase hit.
		return OutEndParameter >= OutStartParameter;
	};
	TArray<FPathFinderMinimizeContactInterval> RawContacts;
	for (int32 CounterpartIndex = 0; CounterpartIndex < CounterpartSamples.Num(); ++CounterpartIndex)
	{
		const TArray<FPathFinderMinimizeSplineSample>& Counterpart = CounterpartSamples[CounterpartIndex];
		const FVector CounterpartExtents = CounterpartVehicleExtents[CounterpartIndex].GetAbs();
		const float CounterpartOverlapVehicleSpacing = CounterpartOverlapVehicleSpacings[CounterpartIndex];
		if (!HasValidSamples(Counterpart) || CounterpartExtents.ContainsNaN()
			|| !FMath::IsFinite(CounterpartExtents.SizeSquared()) || CounterpartExtents.SizeSquared() <= KINDA_SMALL_NUMBER
			|| !FMath::IsFinite(CounterpartOverlapVehicleSpacing) || CounterpartOverlapVehicleSpacing < 0.0f)
		{
			return false;
		}
		for (int32 GreenIndex = 1; GreenIndex < GreenSamples.Num(); ++GreenIndex)
		{
			const FPathFinderMinimizeSplineSample& GreenStart = GreenSamples[GreenIndex - 1];
			const FPathFinderMinimizeSplineSample& GreenEnd = GreenSamples[GreenIndex];
			FMinimizeSweptFootprint GreenFootprint;
			if (!BuildSweptFootprint(GreenStart, GreenEnd, GreenVehicleExtents, GreenOverlapVehicleSpacing, GreenFootprint))
			{
				return false;
			}
			for (int32 CounterpartIndexWithinSpline = 1; CounterpartIndexWithinSpline < Counterpart.Num(); ++CounterpartIndexWithinSpline)
			{
				const FPathFinderMinimizeSplineSample& CounterpartStart = Counterpart[CounterpartIndexWithinSpline - 1];
				const FPathFinderMinimizeSplineSample& CounterpartEnd = Counterpart[CounterpartIndexWithinSpline];
				FMinimizeSweptFootprint CounterpartFootprint;
				if (!BuildSweptFootprint(CounterpartStart, CounterpartEnd, CounterpartExtents,
					CounterpartOverlapVehicleSpacing, CounterpartFootprint))
				{
					return false;
				}
				if (FootprintsOverlap(GreenFootprint, CounterpartFootprint))
				{
					float ContactStartParameter = 0.0f;
					float ContactEndParameter = 1.0f;
					const bool bDegenerateGreenChord = (GreenEnd.Location - GreenStart.Location).SizeSquared() <= KINDA_SMALL_NUMBER;
					if (!bDegenerateGreenChord
						&& !FindContinuousGreenContact(GreenFootprint, GreenStart, GreenEnd, CounterpartFootprint,
							ContactStartParameter, ContactEndParameter))
					{
						continue;
					}
					const float ContactStartDistance = FMath::Lerp(
						GreenStart.DistanceAlongSpline, GreenEnd.DistanceAlongSpline, ContactStartParameter);
					const float ContactEndDistance = FMath::Lerp(
						GreenStart.DistanceAlongSpline, GreenEnd.DistanceAlongSpline, ContactEndParameter);
					if (!FMath::IsFinite(ContactStartDistance) || !FMath::IsFinite(ContactEndDistance)
						|| ContactEndDistance < ContactStartDistance || RawContacts.Num() >= MaxMinimizeSegmentPairComparisons)
					{
						return false;
					}
					RawContacts.Add({ ContactStartDistance, ContactEndDistance });
				}
			}
		}
	}
	if (RawContacts.IsEmpty())
	{
		return false;
	}
	RawContacts.Sort([](const FPathFinderMinimizeContactInterval& Left, const FPathFinderMinimizeContactInterval& Right)
	{
		return Left.StartDistance < Right.StartDistance
			|| (FMath::IsNearlyEqual(Left.StartDistance, Right.StartDistance, KINDA_SMALL_NUMBER) && Left.EndDistance < Right.EndDistance);
	});
	for (const FPathFinderMinimizeContactInterval& Contact : RawContacts)
	{
		if (OutIntervals.IsEmpty() || Contact.StartDistance > OutIntervals.Last().EndDistance + MinimizeContactMergeToleranceCm)
		{
			if (OutIntervals.Num() >= MaxMinimizeContactIntervals)
			{
				OutIntervals.Reset();
				return false;
			}
			OutIntervals.Add(Contact);
		}
		else
		{
			OutIntervals.Last().EndDistance = FMath::Max(OutIntervals.Last().EndDistance, Contact.EndDistance);
		}
	}
	return !OutIntervals.IsEmpty();
}

bool FPathFinderRouteMaintenance::FindMinimizeGeometryContactInterval(
	const TArray<FPathFinderMinimizeSplineSample>& GreenSamples,
	const TArray<TArray<FPathFinderMinimizeSplineSample>>& CounterpartSamples,
	const FVector& GreenVehicleExtents,
	const TArray<FVector>& CounterpartVehicleExtents,
	const float GreenOverlapVehicleSpacing,
	const TArray<float>& CounterpartOverlapVehicleSpacings,
	float& OutStartDistance,
	float& OutEndDistance)
{
	OutStartDistance = 0.0f;
	OutEndDistance = 0.0f;
	TArray<FPathFinderMinimizeContactInterval> Intervals;
	if (!FindMinimizeGeometryContactIntervals(GreenSamples, CounterpartSamples, GreenVehicleExtents,
		CounterpartVehicleExtents, GreenOverlapVehicleSpacing, CounterpartOverlapVehicleSpacings, Intervals))
	{
		return false;
	}
	OutStartDistance = Intervals[0].StartDistance;
	OutEndDistance = Intervals.Last().EndDistance;
	return true;
}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::ExecuteMinimizeServer(
	AFGVehiclePathSegment* const Segment,
	UClass* const EffectiveHologramClass)
{
	using namespace PathFinder::RouteMaintenance;
	if (Segment == nullptr || !Segment->HasAuthority())
	{
		return MakeFailure(TEXT("Route minimization must execute on the server against a live vehicle path segment."));
	}
	const FPathFinderRouteMaintenanceResult Preflight = QueryMinimizeGeometry(Segment, EffectiveHologramClass);
	if (!Preflight.bSucceeded)
	{
		return Preflight;
	}

	const USplineComponent* const GreenSpline = Segment->GetSplineComponent();
	AFGVehiclePathNode* const StartTransfer = Segment->GetStartNode();
	AFGVehiclePathNode* const EndTransfer = Segment->GetEndNode();
	const float GreenLength = GreenSpline != nullptr ? GreenSpline->GetSplineLength() : 0.0f;
	if (GreenSpline == nullptr || StartTransfer == nullptr || EndTransfer == nullptr
		|| !FMath::IsFinite(GreenLength) || GreenLength <= 0.0f)
	{
		return MakeFailure(TEXT("The selected junction route no longer has valid endpoints and a finite spline."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}

	TSet<const AFGVehiclePathSegment*> OldExternalCounterparts;
	for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
	{
		for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
		{
			if (Reference.Segment == nullptr || !Reference.Segment->GetVehiclePathBlocks().IsValidIndex(Reference.PathBlockIndex))
			{
				return MakeFailure(TEXT("The overlap changed before minimization could start."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
			}
			// Keep the full counterpart set until the geometry-only filter below; each split's safety pass excludes only its selected actor.
			if (!OldExternalCounterparts.Contains(Reference.Segment) && OldExternalCounterparts.Num() >= MaxMinimizeCounterparts + 3)
			{
				return MakeFailure(TEXT("The selected junction exceeds the bounded minimization counterpart work budget."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
			}
			OldExternalCounterparts.Add(Reference.Segment);
		}
	}
	if (OldExternalCounterparts.IsEmpty())
	{
		return MakeFailure(TEXT("The selected junction no longer has native overlap blocks."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}

	FPathFinderRouteLengthLimits Limits;
	FString LimitFailure;
	UClass* const ResolvedHologramClass = EffectiveHologramClass != nullptr ? EffectiveHologramClass : ResolveEffectiveHologramClass(Segment);
	if (!TryGetEffectiveLengthLimits(ResolvedHologramClass, Limits, LimitFailure))
	{
		return MakeFailure(MoveTemp(LimitFailure));
	}
	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(Segment);
	if (VehicleSubsystem == nullptr)
	{
		return MakeFailure(TEXT("The vehicle subsystem is unavailable for route-maintenance validation."));
	}

	auto ResolveOptionalBlue = [&](AFGVehiclePathNode* const Transfer, const bool bStart, AFGVehiclePathSegment*& OutBlue)
	{
		OutBlue = nullptr;
		const TArray<AFGVehiclePathSegment*>& Arriving = Transfer->GetArrivingConnections();
		const TArray<AFGVehiclePathSegment*>& Leaving = Transfer->GetLeavingConnections();
		if (Arriving.Num() != 1 || Leaving.Num() != 1
			|| (bStart ? Leaving[0] : Arriving[0]) != Segment)
		{
			return;
		}
		AFGVehiclePathSegment* const Candidate = bStart ? Arriving[0] : Leaving[0];
		if (Candidate == Segment || Candidate->IsJunctionBlock()
			|| !IsCompatibleTransfer(bStart ? Candidate : Segment, bStart ? Segment : Candidate)
			|| !HasValidRuntimeLength(Candidate, Limits)
			|| VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(Transfer->GetPathNodeGUID()) != nullptr)
		{
			return;
		}
		for (const AFGWheeledVehicleIdentifier* Identifier : VehicleSubsystem->GetAllVehicles())
		{
			if (Identifier != nullptr && Identifier->GetVehicleRoute().Contains(Transfer->GetPathNodeGUID()))
			{
				return;
			}
		}
		OutBlue = Candidate;
	};

	AFGVehiclePathSegment* PreviousBlue = nullptr;
	AFGVehiclePathSegment* NextBlue = nullptr;
	ResolveOptionalBlue(StartTransfer, true, PreviousBlue);
	ResolveOptionalBlue(EndTransfer, false, NextBlue);

	// Adjacent clear path sections are internal to the selected junction and must not contribute to the overlap interval.
	TSet<const AFGVehiclePathSegment*> GeometryInternalActors;
	GeometryInternalActors.Add(Segment);
	if (PreviousBlue != nullptr) { GeometryInternalActors.Add(PreviousBlue); }
	if (NextBlue != nullptr) { GeometryInternalActors.Add(NextBlue); }
	RemoveInternalActors(OldExternalCounterparts, GeometryInternalActors);
	if (OldExternalCounterparts.IsEmpty())
	{
		return MakeFailure(TEXT("The selected junction has no external overlap counterpart after route-chain resolution."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	int32 GreenSampleCount = 0;
	TArray<int32> CounterpartSampleCounts;
	if (OldExternalCounterparts.Num() > MaxMinimizeCounterparts)
	{
		return MakeFailure(TEXT("The selected junction exceeds the bounded minimization counterpart work budget."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	CounterpartSampleCounts.Reserve(OldExternalCounterparts.Num());
	for (const AFGVehiclePathSegment* const Counterpart : OldExternalCounterparts)
	{
		const USplineComponent* const CounterpartSpline = Counterpart != nullptr ? Counterpart->GetSplineComponent() : nullptr;
		int32 SampleCount = 0;
		if (!TryGetBoundedSplineSampleCount(CounterpartSpline, SampleCount))
		{
			return MakeFailure(TEXT("An external overlap counterpart has no bounded finite vehicle-footprint geometry for minimization."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
		}
		CounterpartSampleCounts.Add(SampleCount);
	}
	if (!TryGetBoundedSplineSampleCount(GreenSpline, GreenSampleCount)
		|| !ValidateMinimizeGeometryWorkBudget(GreenSampleCount, CounterpartSampleCounts))
	{
		return MakeFailure(TEXT("The selected junction exceeds the bounded minimization geometry work budget."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	TArray<FPathFinderMinimizeSplineSample> GreenGeometrySamples;
	FVector GreenVehicleExtents;
	float GreenOverlapVehicleSpacing = 0.0f;
	if (!BuildBoundedWorldSplineSamples(GreenSpline, GreenGeometrySamples)
		|| !GetLargestAllowedVehicleExtents(Segment, GreenVehicleExtents)
		|| !ReadRuntimeOverlapVehicleSpacing(Segment, GreenOverlapVehicleSpacing))
	{
		return MakeFailure(TEXT("The selected junction has no bounded finite vehicle-footprint geometry for minimization."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
	}
	TArray<TArray<FPathFinderMinimizeSplineSample>> CounterpartGeometrySamples;
	TArray<FVector> CounterpartVehicleExtents;
	TArray<float> CounterpartOverlapVehicleSpacings;
	CounterpartGeometrySamples.Reserve(OldExternalCounterparts.Num());
	CounterpartVehicleExtents.Reserve(OldExternalCounterparts.Num());
	CounterpartOverlapVehicleSpacings.Reserve(OldExternalCounterparts.Num());
	for (const AFGVehiclePathSegment* const Counterpart : OldExternalCounterparts)
	{
		const USplineComponent* const CounterpartSpline = Counterpart != nullptr ? Counterpart->GetSplineComponent() : nullptr;
		TArray<FPathFinderMinimizeSplineSample> Samples;
		FVector Extents;
		float CounterpartSpacing = 0.0f;
		if (!BuildBoundedWorldSplineSamples(CounterpartSpline, Samples)
			|| !GetLargestAllowedVehicleExtents(Counterpart, Extents)
			|| !ReadRuntimeOverlapVehicleSpacing(Counterpart, CounterpartSpacing))
		{
			return MakeFailure(TEXT("An external overlap counterpart has no bounded finite vehicle-footprint geometry for minimization."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
		}
		CounterpartGeometrySamples.Add(MoveTemp(Samples));
		CounterpartVehicleExtents.Add(Extents);
		CounterpartOverlapVehicleSpacings.Add(CounterpartSpacing);
	}
	TArray<FPathFinderMinimizeContactInterval> ContactIntervals;
	if (!FindMinimizeGeometryContactIntervals(GreenGeometrySamples, CounterpartGeometrySamples, GreenVehicleExtents,
		CounterpartVehicleExtents, GreenOverlapVehicleSpacing, CounterpartOverlapVehicleSpacings, ContactIntervals))
	{
		FPathFinderRouteMaintenanceResult Failure = MakeFailure(
			TEXT("The external overlap footprint has no safe finite retained interval."), EPathFinderRouteMaintenanceStatus::NoSafeShortening);
		Failure.DiagnosticPhase = TEXT("minimize.geometry-contact");
		Failure.DiagnosticGreenLength = GreenLength;
		Failure.DiagnosticOverlapStart = 0.0f;
		Failure.DiagnosticOverlapEnd = 0.0f;
		return Failure;
	}
	const float OverlapStart = ContactIntervals[0].StartDistance;
	const float OverlapEnd = ContactIntervals.Last().EndDistance;

	TArray<float> PartitionCutDistances;
	if (!PlanMinimizePartitionCuts(GreenLength, ContactIntervals, Limits, PartitionCutDistances))
	{
		FPathFinderRouteMaintenanceResult Failure = MakeFailure(
			TEXT("The overlap cannot be split into legal path sections without changing the route geometry."),
			EPathFinderRouteMaintenanceStatus::NoSafeShortening);
		Failure.DiagnosticPhase = TEXT("minimize.plan-partition");
		Failure.DiagnosticGreenLength = GreenLength;
		Failure.DiagnosticOverlapStart = OverlapStart;
		Failure.DiagnosticOverlapEnd = OverlapEnd;
		Failure.DiagnosticDetails = TEXT("stage=declined geometryPreserved=true cuts=0");
		return Failure;
	}

	AFGVehiclePathSegment* SurvivingTail = Segment;
	float SurvivingTailStartDistance = 0.0f;
	FPathFinderRouteMaintenanceResult LastCommittedSplit;
	for (int32 CutIndex = 0; CutIndex < PartitionCutDistances.Num(); ++CutIndex)
	{
		const float OriginalCutDistance = PartitionCutDistances[CutIndex];
		const float CutDistanceOnTail = OriginalCutDistance - SurvivingTailStartDistance;
		if (SurvivingTail == nullptr || !FMath::IsFinite(CutDistanceOnTail)
			|| CutDistanceOnTail <= KINDA_SMALL_NUMBER || !HasValidRuntimeLength(SurvivingTail, Limits))
		{
			if (CutIndex == 0)
			{
				return MakeFailure(TEXT("The planned minimization cut is no longer legal on the selected route."), EPathFinderRouteMaintenanceStatus::CannotMinimize);
			}
			LastCommittedSplit.FailureReason = TEXT("A completed minimization prefix was retained because the remaining child could no longer accept its planned cut.");
			LastCommittedSplit.DiagnosticPhase = TEXT("minimize.partition-partial");
			LastCommittedSplit.DiagnosticDetails = FString::Printf(TEXT("stage=tail-preflight-declined geometryPreserved=true cutsApplied=%d cutsPlanned=%d originalCutCm=%.3f"), CutIndex, PartitionCutDistances.Num(), OriginalCutDistance);
			return LastCommittedSplit;
		}

		TSet<const AFGVehiclePathSegment*> SafetyExcludedActors;
		SafetyExcludedActors.Add(SurvivingTail);
		const FPathFinderRouteMaintenanceResult CounterpartValidation = RevalidateMinimizeExternalCounterparts(
			SurvivingTail, SafetyExcludedActors);
		if (!CounterpartValidation.bSucceeded)
		{
			if (CutIndex == 0)
			{
				return CounterpartValidation;
			}
			LastCommittedSplit.FailureReason = FString::Printf(TEXT("A completed minimization prefix was retained; the next cut was safely declined: %s"), *CounterpartValidation.FailureReason);
			LastCommittedSplit.DiagnosticPhase = TEXT("minimize.partition-partial");
			LastCommittedSplit.DiagnosticDetails = FString::Printf(TEXT("stage=counterpart-preflight-declined geometryPreserved=true cutsApplied=%d cutsPlanned=%d originalCutCm=%.3f"), CutIndex, PartitionCutDistances.Num(), OriginalCutDistance);
			return LastCommittedSplit;
		}

		FPathFinderRouteMaintenanceResult SplitResult = ExecuteSplitServer(SurvivingTail, CutDistanceOnTail, ResolvedHologramClass);
		if (!SplitResult.bSucceeded)
		{
			if (SplitResult.Outcome == EPathFinderRouteMaintenanceOutcome::NativePartialFailure || CutIndex == 0)
			{
				return SplitResult;
			}
			LastCommittedSplit.FailureReason = FString::Printf(TEXT("A completed minimization prefix was retained; native split %d was safely declined: %s"), CutIndex + 1, *SplitResult.FailureReason);
			LastCommittedSplit.DiagnosticPhase = TEXT("minimize.partition-partial");
			LastCommittedSplit.DiagnosticDetails = FString::Printf(TEXT("stage=native-cut-declined geometryPreserved=true cutsApplied=%d cutsPlanned=%d originalCutCm=%.3f"), CutIndex, PartitionCutDistances.Num(), OriginalCutDistance);
			return LastCommittedSplit;
		}

		SplitResult.Status = EPathFinderRouteMaintenanceStatus::MinimizeUpdated;
		SplitResult.DiagnosticGreenLength = GreenLength;
		SplitResult.DiagnosticOverlapStart = OverlapStart;
		SplitResult.DiagnosticOverlapEnd = OverlapEnd;
		SplitResult.DiagnosticPhase = CutIndex + 1 == PartitionCutDistances.Num()
			? TEXT("minimize.partition-complete") : TEXT("minimize.partition-progress");
		SplitResult.DiagnosticDetails = FString::Printf(TEXT("stage=committed geometryPreserved=true cutsApplied=%d cutsPlanned=%d originalCutCm=%.3f tailCutCm=%.3f contactIntervals=%d"), CutIndex + 1, PartitionCutDistances.Num(), OriginalCutDistance, CutDistanceOnTail, ContactIntervals.Num());
		LastCommittedSplit = SplitResult;
		if (CutIndex + 1 == PartitionCutDistances.Num())
		{
			return LastCommittedSplit;
		}
		if (SplitResult.CreatedNode == nullptr || SplitResult.CreatedNode->GetLeavingConnections().Num() != 1
			|| SplitResult.CreatedNode->GetLeavingConnections()[0] == nullptr)
		{
			LastCommittedSplit.FailureReason = TEXT("A completed minimization prefix was retained because the surviving child was unavailable for the next planned cut.");
			LastCommittedSplit.DiagnosticPhase = TEXT("minimize.partition-partial");
			LastCommittedSplit.DiagnosticDetails = FString::Printf(TEXT("stage=missing-surviving-child geometryPreserved=true cutsApplied=%d cutsPlanned=%d"), CutIndex + 1, PartitionCutDistances.Num());
			return LastCommittedSplit;
		}
		SurvivingTail = SplitResult.CreatedNode->GetLeavingConnections()[0];
		SurvivingTailStartDistance = OriginalCutDistance;
	}
	return MakeFailure(TEXT("The minimization planner produced no executable partition cuts."), EPathFinderRouteMaintenanceStatus::CannotMinimize);

}

FPathFinderRouteMaintenanceResult FPathFinderRouteMaintenance::MendPathSection(
	AFGVehiclePathSegment* const Segment,
	const float AimDistanceAlongSpline)
{
	using namespace PathFinder::RouteMaintenance;
	if (!IsValid(Segment) || !Segment->HasAuthority())
	{
		return MakeFailure(TEXT("Route mending must execute on the server against a live vehicle path segment."));
	}
	if (!HasNoVehiclesOrReservations(Segment))
	{
		return MakeFailure(TEXT("The selected route is occupied or has an active or unknown path-block reservation."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
	}

	AFGVehicleSubsystem* const VehicleSubsystem = AFGVehicleSubsystem::Get(Segment);
	const USplineComponent* const SelectedSpline = Segment->GetSplineComponent();
	const float SelectedLength = SelectedSpline != nullptr ? SelectedSpline->GetSplineLength() : 0.0f;
	auto HasFiniteOrderedBounds = [](const FBox& Bounds) -> bool
	{
		return Bounds.IsValid
			&& !Bounds.Min.ContainsNaN() && !Bounds.Max.ContainsNaN()
			&& FMath::IsFinite(Bounds.Min.X) && FMath::IsFinite(Bounds.Min.Y) && FMath::IsFinite(Bounds.Min.Z)
			&& FMath::IsFinite(Bounds.Max.X) && FMath::IsFinite(Bounds.Max.Y) && FMath::IsFinite(Bounds.Max.Z)
			&& Bounds.Min.X <= Bounds.Max.X && Bounds.Min.Y <= Bounds.Max.Y && Bounds.Min.Z <= Bounds.Max.Z;
	};
	const FBox SelectedBounds = IsValid(Segment) ? Segment->CalculateBounds() : FBox(ForceInit);
	if (VehicleSubsystem == nullptr || Segment->GetWorld() == nullptr || SelectedSpline == nullptr
		|| !FMath::IsFinite(SelectedLength) || SelectedLength <= 0.0f
		|| !FMath::IsFinite(AimDistanceAlongSpline) || AimDistanceAlongSpline < 0.0f || AimDistanceAlongSpline > SelectedLength
		|| !HasFiniteOrderedBounds(SelectedBounds))
	{
		return MakeFailure(TEXT("The selected vehicle path has no valid world, subsystem, finite spline, or aim distance."));
	}

	const AFGVehiclePathSegment* EligibleNeighbor = nullptr;
	auto QueueSingleRevalidation = [&]() -> FPathFinderRouteMaintenanceResult
	{
		if (!HasNoVehiclesOrReservations(Segment)
			|| (EligibleNeighbor != nullptr && !HasNoVehiclesOrReservations(EligibleNeighbor)))
		{
			return MakeFailure(TEXT("A route section is occupied or has an active or unknown path-block reservation."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
		}
		VehicleSubsystem->InvalidateVehiclePathsInVolume(SelectedBounds);
		FPathFinderRouteMaintenanceResult Result = MakeSuccess();
		Result.Status = EPathFinderRouteMaintenanceStatus::MendRevalidationQueued;
		return Result;
	};

	const bool bAimNearStart = AimDistanceAlongSpline <= SelectedLength * 0.5f;
	AFGVehiclePathNode* const SharedNode = bAimNearStart ? Segment->GetStartNode() : Segment->GetEndNode();
	if (SharedNode == nullptr)
	{
		return QueueSingleRevalidation();
	}
	const TArray<AFGVehiclePathSegment*>& Arriving = SharedNode->GetArrivingConnections();
	const TArray<AFGVehiclePathSegment*>& Leaving = SharedNode->GetLeavingConnections();
	if (Arriving.Num() != 1 || Leaving.Num() != 1 || Arriving[0] == nullptr || Leaving[0] == nullptr
		|| Arriving[0] == Leaving[0] || (Arriving[0] != Segment && Leaving[0] != Segment))
	{
		return QueueSingleRevalidation();
	}

	AFGVehiclePathSegment* const Incoming = Arriving[0];
	AFGVehiclePathSegment* const Outgoing = Leaving[0];
	AFGVehiclePathNode* const StartNode = Incoming->GetStartNode();
	AFGVehiclePathNode* const EndNode = Outgoing->GetEndNode();
	if (Incoming == Outgoing || Incoming->GetEndNode() != SharedNode || Outgoing->GetStartNode() != SharedNode
		|| StartNode == nullptr || EndNode == nullptr || StartNode == EndNode
		|| Incoming->IsJunctionBlock() || Outgoing->IsJunctionBlock() || IsLegacySegment(Incoming) || IsLegacySegment(Outgoing)
		|| !IsCompatibleTransfer(Incoming, Outgoing))
	{
		return QueueSingleRevalidation();
	}
	EligibleNeighbor = Incoming == Segment ? Outgoing : Incoming;
	if (!HasNoVehiclesOrReservations(Segment) || !HasNoVehiclesOrReservations(EligibleNeighbor))
	{
		return MakeFailure(TEXT("A route section is occupied or has an active or unknown path-block reservation."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
	}

	TSet<const AFGVehiclePathSegment*> OriginalCounterparts;
	if (!CollectMergeExternalCounterparts(Incoming, Outgoing, OriginalCounterparts) || !OriginalCounterparts.IsEmpty())
	{
		return QueueSingleRevalidation();
	}
	for (const AFGVehiclePathSegment* const Original : { Incoming, Outgoing })
	{
		for (const FVehiclePathBlock& Block : Original->GetVehiclePathBlocks())
		{
			if (!Block.OverlappingBlocks.IsEmpty())
			{
				return QueueSingleRevalidation();
			}
		}
	}

	const FGuid SharedNodeGuid = SharedNode->GetPathNodeGUID();
	if (VehicleSubsystem->FindDockingStationIdentifierForPathNodeGuid(SharedNodeGuid) != nullptr)
	{
		return QueueSingleRevalidation();
	}
	UClass* const IncomingHologram = ResolveEffectiveHologramClass(Incoming);
	UClass* const OutgoingHologram = ResolveEffectiveHologramClass(Outgoing);
	FPathFinderRouteLengthLimits Limits;
	FString LimitFailureReason;
	const USplineComponent* const IncomingSpline = Incoming->GetSplineComponent();
	const USplineComponent* const OutgoingSpline = Outgoing->GetSplineComponent();
	const float IncomingLength = IncomingSpline != nullptr ? IncomingSpline->GetSplineLength() : 0.0f;
	const float OutgoingLength = OutgoingSpline != nullptr ? OutgoingSpline->GetSplineLength() : 0.0f;
	if (IncomingHologram == nullptr || IncomingHologram != OutgoingHologram
		|| !TryGetEffectiveLengthLimits(IncomingHologram, Limits, LimitFailureReason)
		|| IncomingSpline == nullptr || OutgoingSpline == nullptr
		|| !FMath::IsFinite(IncomingLength) || !FMath::IsFinite(OutgoingLength)
		|| IncomingLength < Limits.MinimumLength || IncomingLength > Limits.MaximumLength
		|| OutgoingLength < Limits.MinimumLength || OutgoingLength > Limits.MaximumLength)
	{
		return QueueSingleRevalidation();
	}

	const FBox IncomingOldBounds = Incoming->CalculateBounds();
	const FBox OutgoingOldBounds = Outgoing->CalculateBounds();
	if (!HasFiniteOrderedBounds(IncomingOldBounds) || !HasFiniteOrderedBounds(OutgoingOldBounds))
	{
		return QueueSingleRevalidation();
	}

	TArray<FSplinePointData> IncomingPoints = IncomingSpline->GetSplineData(ESplineCoordinateSpace::Local);
	TArray<FSplinePointData> OutgoingPoints = OutgoingSpline->GetSplineData(ESplineCoordinateSpace::Local);
	bool bGradeMismatch = false;
	if (!PathFinder::RouteMaintenance::StraightenMendTangents(
		IncomingPoints, Incoming->GetActorTransform(), OutgoingPoints, Outgoing->GetActorTransform(), &bGradeMismatch))
	{
		FPathFinderRouteMaintenanceResult Result = QueueSingleRevalidation();
		if (Result.bSucceeded && bGradeMismatch)
		{
			Result.Status = EPathFinderRouteMaintenanceStatus::MendGradeMismatchRevalidationQueued;
		}
		return Result;
	}

	FSplitRollbackSnapshot IncomingSnapshot;
	FSplitRollbackSnapshot OutgoingSnapshot;
	const auto IncomingAllowedVehicleTypes = Incoming->GetAllowedVehicleTypes();
	const auto OutgoingAllowedVehicleTypes = Outgoing->GetAllowedVehicleTypes();
	const float IncomingCollisionExtent = Incoming->GetCollisionExtent();
	const float OutgoingCollisionExtent = Outgoing->GetCollisionExtent();
	if (!CaptureSplitRollbackSnapshot(Incoming, IncomingSnapshot) || !CaptureSplitRollbackSnapshot(Outgoing, OutgoingSnapshot))
	{
		return QueueSingleRevalidation();
	}
	AFGBuildableSubsystem* const BuildableSubsystem = AFGBuildableSubsystem::Get(Segment->GetWorld());
	if (BuildableSubsystem == nullptr)
	{
		return QueueSingleRevalidation();
	}

	TArray<AFGBuildable*> StagedBuildables;
	AFGVehiclePathSegment* const StagedIncoming = StageReplacement(
		BuildableSubsystem, Incoming, StartNode, SharedNode, IncomingPoints, StagedBuildables);
	AFGVehiclePathSegment* const StagedOutgoing = StageReplacement(
		BuildableSubsystem, Outgoing, SharedNode, EndNode, OutgoingPoints, StagedBuildables);
	auto IsRegisteredAtEndpoints = [](const AFGVehiclePathSegment* const Candidate) -> bool
	{
		return IsValid(Candidate) && Candidate->GetStartNode() != nullptr && Candidate->GetEndNode() != nullptr
			&& Candidate->GetStartNode()->GetLeavingConnections().Contains(const_cast<AFGVehiclePathSegment*>(Candidate))
			&& Candidate->GetEndNode()->GetArrivingConnections().Contains(const_cast<AFGVehiclePathSegment*>(Candidate));
	};
	auto DestroyStaged = [&](AFGBuildable* const Keep = nullptr) -> bool
	{
		bool bClean = true;
		for (AFGBuildable* const Staged : StagedBuildables)
		{
			if (Staged != nullptr && Staged != Keep && IsValid(Staged) && !Staged->Destroy())
			{
				bClean = false;
			}
		}
		return bClean;
	};
	if (StagedIncoming == nullptr || StagedOutgoing == nullptr)
	{
		if ((IsValid(StagedIncoming) && !HasNoVehiclesOrReservations(StagedIncoming))
			|| (IsValid(StagedOutgoing) && !HasNoVehiclesOrReservations(StagedOutgoing)))
		{
			return MakePartialFailure(TEXT("A staged mend segment became occupied or reserved; staged segments were retained for manual repair."));
		}
		const bool bClean = DestroyStaged();
		const bool bOriginalEndpointsPreserved = IsRegisteredAtEndpoints(Incoming) && IsRegisteredAtEndpoints(Outgoing);
		if (!bClean || !bOriginalEndpointsPreserved)
		{
			return MakePartialFailure(FString::Printf(TEXT("A staged mend segment failed validation. Cleanup success=%d; original endpoint registrations preserved=%d."), bClean ? 1 : 0, bOriginalEndpointsPreserved ? 1 : 0));
		}
		return QueueSingleRevalidation();
	}

	auto IsAbsentFromEndpoints = [](const AFGVehiclePathSegment* const Candidate,
		AFGVehiclePathNode* const CandidateStart, AFGVehiclePathNode* const CandidateEnd) -> bool
	{
		return CandidateStart != nullptr && CandidateEnd != nullptr
			&& !CandidateStart->GetLeavingConnections().Contains(const_cast<AFGVehiclePathSegment*>(Candidate))
			&& !CandidateEnd->GetArrivingConnections().Contains(const_cast<AFGVehiclePathSegment*>(Candidate));
	};
	auto QueueChangedRevalidation = [&](const FBox& IncomingNewBounds, const FBox& OutgoingNewBounds)
	{
		TArray<FBox> BoundsList;
		if (!HasFiniteOrderedBounds(IncomingOldBounds) || !HasFiniteOrderedBounds(OutgoingOldBounds)
			|| !HasFiniteOrderedBounds(IncomingNewBounds) || !HasFiniteOrderedBounds(OutgoingNewBounds))
		{
			return;
		}
		BoundsList.Add(IncomingOldBounds);
		BoundsList.Add(OutgoingOldBounds);
		BoundsList.Add(IncomingNewBounds);
		BoundsList.Add(OutgoingNewBounds);
		VehicleSubsystem->InvalidateVehiclePathsInVolumeList(BoundsList);
	};
	auto SnapshotStillCurrent = [&](const AFGVehiclePathSegment* const Original,
		const FSplitRollbackSnapshot& Snapshot) -> bool
	{
		const USplineComponent* const Spline = Original != nullptr ? Original->GetSplineComponent() : nullptr;
		return IsValid(Original) && Spline != nullptr && Original->GetClass() == Snapshot.SegmentClass
			&& Original->GetStartNode() == Snapshot.StartNode && Original->GetEndNode() == Snapshot.EndNode
			&& IsRegisteredAtEndpoints(Original)
			&& Original->GetActorTransform().Equals(Snapshot.ActorTransform, KINDA_SMALL_NUMBER)
			&& Original->GetAllowedVehicleTypes() == (Original == Incoming ? IncomingAllowedVehicleTypes : OutgoingAllowedVehicleTypes)
			&& FMath::IsNearlyEqual(Original->GetCollisionExtent(), Original == Incoming ? IncomingCollisionExtent : OutgoingCollisionExtent)
			&& ResolveEffectiveHologramClass(Original) == Snapshot.HologramClass
			&& SplinePointsMatch(Spline->GetSplineData(ESplineCoordinateSpace::Local), Snapshot.LocalSplinePoints);
	};
	auto StageReadbackValid = [&](const AFGVehiclePathSegment* const Original, const AFGVehiclePathSegment* const Staged,
		const FSplitRollbackSnapshot& Snapshot, const TArray<FSplinePointData>& ExpectedPoints) -> bool
	{
		const USplineComponent* const Spline = Staged != nullptr ? Staged->GetSplineComponent() : nullptr;
		const float Length = Spline != nullptr ? Spline->GetSplineLength() : 0.0f;
		return IsValid(Original) && IsValid(Staged) && Staged->GetClass() == Original->GetClass()
			&& Staged->GetStartNode() == Snapshot.StartNode && Staged->GetEndNode() == Snapshot.EndNode
			&& Staged->GetActorTransform().Equals(Snapshot.ActorTransform, KINDA_SMALL_NUMBER)
			&& Staged->GetAllowedVehicleTypes() == Original->GetAllowedVehicleTypes()
			&& FMath::IsNearlyEqual(Staged->GetCollisionExtent(), Original->GetCollisionExtent())
			&& ResolveEffectiveHologramClass(Staged) == Snapshot.HologramClass
			&& Spline != nullptr && FMath::IsFinite(Length) && Length >= Limits.MinimumLength && Length <= Limits.MaximumLength
			&& SplinePointsMatch(Spline->GetSplineData(ESplineCoordinateSpace::Local), ExpectedPoints)
			&& IsRegisteredAtEndpoints(Staged);
	};
	TSet<const void*> MendIgnoredActorIdentities{ Incoming, Outgoing, StagedIncoming, StagedOutgoing };
	TSet<const AFGVehiclePathSegment*> StagedExternalCounterparts;
	const bool bStagedExternalOverlapFree = CollectMergeExternalCounterparts(
		StagedIncoming, StagedOutgoing, StagedExternalCounterparts, nullptr, &MendIgnoredActorIdentities)
		&& StagedExternalCounterparts.IsEmpty();
	const FBox IncomingNewBounds = StagedIncoming->CalculateBounds();
	const FBox OutgoingNewBounds = StagedOutgoing->CalculateBounds();
	const bool bStagedValid = StageReadbackValid(Incoming, StagedIncoming, IncomingSnapshot, IncomingPoints)
		&& StageReadbackValid(Outgoing, StagedOutgoing, OutgoingSnapshot, OutgoingPoints)
		&& SnapshotStillCurrent(Incoming, IncomingSnapshot) && SnapshotStillCurrent(Outgoing, OutgoingSnapshot)
		&& StagedIncoming->GetAllowedVehicleTypes() == IncomingAllowedVehicleTypes
		&& StagedOutgoing->GetAllowedVehicleTypes() == OutgoingAllowedVehicleTypes
		&& StagedIncoming->GetAllowedVehicleTypes() == StagedOutgoing->GetAllowedVehicleTypes()
		&& FMath::IsNearlyEqual(StagedIncoming->GetCollisionExtent(), IncomingCollisionExtent)
		&& FMath::IsNearlyEqual(StagedOutgoing->GetCollisionExtent(), OutgoingCollisionExtent)
		&& bStagedExternalOverlapFree && IncomingNewBounds.IsValid && OutgoingNewBounds.IsValid;
	const bool bOriginalsFree = HasNoVehiclesOrReservations(Incoming) && HasNoVehiclesOrReservations(Outgoing);
	const bool bStagesFree = HasNoVehiclesOrReservations(StagedIncoming) && HasNoVehiclesOrReservations(StagedOutgoing);
	if (!bStagesFree)
	{
		return MakePartialFailure(TEXT("A staged mend segment became occupied or reserved before commit; staged segments were retained for manual repair."));
	}
	if (!bStagedValid || !bOriginalsFree)
	{
		const bool bClean = DestroyStaged();
		const bool bOriginalEndpointsPreserved = IsRegisteredAtEndpoints(Incoming) && IsRegisteredAtEndpoints(Outgoing);
		if (!bClean || !bOriginalEndpointsPreserved)
		{
			return MakePartialFailure(FString::Printf(TEXT("Mend staging validation failed. Cleanup success=%d; original endpoint registrations preserved=%d."), bClean ? 1 : 0, bOriginalEndpointsPreserved ? 1 : 0));
		}
		if (!bOriginalsFree)
		{
			if (!SnapshotStillCurrent(Incoming, IncomingSnapshot) || !SnapshotStillCurrent(Outgoing, OutgoingSnapshot)
				|| !IsAbsentFromEndpoints(StagedIncoming, StartNode, SharedNode)
				|| !IsAbsentFromEndpoints(StagedOutgoing, SharedNode, EndNode))
			{
				return MakePartialFailure(TEXT("Mend contention occurred before commit, but original state or staged endpoint cleanup could not be verified."));
			}
			return MakeFailure(TEXT("A route section became occupied or reserved before mend commit; staged segments were removed."), EPathFinderRouteMaintenanceStatus::RouteOccupied);
		}
		return QueueSingleRevalidation();
	}

	if (!Incoming->Destroy())
	{
		if (IsValid(Incoming) && IsRegisteredAtEndpoints(Incoming))
		{
			const bool bClean = DestroyStaged();
			const bool bOriginalEndpointsPreserved = IsRegisteredAtEndpoints(Incoming) && IsRegisteredAtEndpoints(Outgoing);
			return MakePartialFailure(bClean && bOriginalEndpointsPreserved
				? TEXT("The incoming original segment refused deletion; both originals remain and staged mend segments were removed.")
				: TEXT("The incoming original segment refused deletion; staged cleanup or original endpoint verification failed."));
		}
		FString RestoreFailure;
		AFGVehiclePathSegment* const RestoredIncoming = RestoreSplitRollbackSnapshot(IncomingSnapshot, RestoreFailure);
		const bool bRestored = IsRegisteredAtEndpoints(RestoredIncoming);
		const bool bClean = DestroyStaged(bRestored ? nullptr : StagedIncoming);
		QueueChangedRevalidation(IncomingNewBounds, OutgoingNewBounds);
		if (!bRestored)
		{
			return MakePartialFailure(FString::Printf(TEXT("The incoming delete reported failure after endpoint registration changed; restoration failed (%s), so the checked incoming stand-in was retained. Cleanup success=%d."), *RestoreFailure, bClean ? 1 : 0));
		}
		const bool bRollbackTopologyValid = IsRegisteredAtEndpoints(RestoredIncoming)
			&& IsRegisteredAtEndpoints(Outgoing)
			&& (!bClean || (IsAbsentFromEndpoints(StagedIncoming, StartNode, SharedNode)
				&& IsAbsentFromEndpoints(StagedOutgoing, SharedNode, EndNode)));
		return MakePartialFailure(bClean && bRollbackTopologyValid
			? TEXT("The incoming delete reported failure after endpoint registration changed; the original was restored and staged segments were removed.")
			: TEXT("The incoming original was restored after a delete failure, but staged cleanup or endpoint verification failed."));
	}
	if (!IsAbsentFromEndpoints(Incoming, StartNode, SharedNode) || !IsRegisteredAtEndpoints(StagedIncoming))
	{
		FString RestoreFailure;
		AFGVehiclePathSegment* const RestoredIncoming = RestoreSplitRollbackSnapshot(IncomingSnapshot, RestoreFailure);
		const bool bRestored = IsRegisteredAtEndpoints(RestoredIncoming);
		const bool bClean = DestroyStaged(bRestored ? nullptr : StagedIncoming);
		QueueChangedRevalidation(IncomingNewBounds, OutgoingNewBounds);
		if (!bRestored)
		{
			return MakePartialFailure(FString::Printf(TEXT("Incoming endpoint registration changed after deletion; the checked stand-in was retained because restoration failed: %s. Staged cleanup success=%d."), *RestoreFailure, bClean ? 1 : 0));
		}
		if (!bClean || !IsRegisteredAtEndpoints(RestoredIncoming) || !IsRegisteredAtEndpoints(Outgoing))
		{
			return MakePartialFailure(TEXT("Incoming endpoint registration changed after deletion; restoration succeeded but staged cleanup or endpoint verification failed."));
		}
		return MakePartialFailure(TEXT("Incoming endpoint registration changed after deletion; the original was restored and staged replacements were removed."));
	}

	if (!Outgoing->Destroy())
	{
		const bool bOutgoingStillRegistered = IsValid(Outgoing) && IsRegisteredAtEndpoints(Outgoing);
		FString RestoreFailure;
		AFGVehiclePathSegment* const RestoredIncoming = RestoreSplitRollbackSnapshot(IncomingSnapshot, RestoreFailure);
		const bool bRestored = IsRegisteredAtEndpoints(RestoredIncoming);
		const bool bIncomingClean = bRestored && IsValid(StagedIncoming) ? StagedIncoming->Destroy() : bRestored;
		const bool bOutgoingClean = bOutgoingStillRegistered
			? (!IsValid(StagedOutgoing) || StagedOutgoing->Destroy())
			: true;
		const bool bIncomingRollbackTopologyValid = IsRegisteredAtEndpoints(RestoredIncoming)
			&& (!bIncomingClean || IsAbsentFromEndpoints(StagedIncoming, StartNode, SharedNode));
		const bool bOutgoingRollbackTopologyValid = bOutgoingStillRegistered
			? (IsRegisteredAtEndpoints(Outgoing) && (!bOutgoingClean || IsAbsentFromEndpoints(StagedOutgoing, SharedNode, EndNode)))
			: IsRegisteredAtEndpoints(StagedOutgoing);
		QueueChangedRevalidation(IncomingNewBounds, OutgoingNewBounds);
		if (!bRestored)
		{
			return MakePartialFailure(FString::Printf(TEXT("The outgoing delete reported failure; incoming restoration failed (%s), so its checked stand-in was retained. Outgoing stage cleanup success=%d; outgoing original still registered=%d."), *RestoreFailure, bOutgoingClean ? 1 : 0, bOutgoingStillRegistered ? 1 : 0));
		}
		if (!bIncomingClean || !bOutgoingClean || !bIncomingRollbackTopologyValid || !bOutgoingRollbackTopologyValid)
		{
			return MakePartialFailure(TEXT("The outgoing original refused deletion; incoming geometry was restored, but staged cleanup failed."));
		}
		return MakePartialFailure(bOutgoingStillRegistered
			? TEXT("The outgoing original refused deletion; incoming geometry was restored and staged stand-ins were removed.")
			: TEXT("The outgoing delete reported failure after its endpoint registration changed; incoming geometry was restored and the checked outgoing stand-in was retained."));
	}

	if (!IsAbsentFromEndpoints(Incoming, StartNode, SharedNode)
		|| !IsAbsentFromEndpoints(Outgoing, SharedNode, EndNode)
		|| !IsRegisteredAtEndpoints(StagedIncoming) || !IsRegisteredAtEndpoints(StagedOutgoing)
		|| IsValid(Incoming) || IsValid(Outgoing))
	{
		QueueChangedRevalidation(IncomingNewBounds, OutgoingNewBounds);
		return MakePartialFailure(TEXT("Native deletion left unexpected original or endpoint registrations after mend; both staged segments were retained as the checked path."));
	}

	QueueChangedRevalidation(IncomingNewBounds, OutgoingNewBounds);
	FPathFinderRouteMaintenanceResult Result = MakeSuccess();
	Result.Status = EPathFinderRouteMaintenanceStatus::MendStraightenedAndQueued;
	return Result;
}
