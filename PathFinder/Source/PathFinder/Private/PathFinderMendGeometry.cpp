#include "PathFinderMendGeometry.h"

namespace PathFinder::RouteMaintenance
{
	namespace MendGeometry
	{
		constexpr float SeamLocationToleranceCm = 1.0f;
		constexpr float MinSpanLengthCm = 1.0f;
		constexpr float DirectionToleranceDegrees = 2.0f;
		constexpr float FlankCurveToleranceDegrees = 10.0f;
		constexpr float MaxForwardTangentAngleDegrees = 75.0f;

		bool IsFiniteVector(const FVector& Value)
		{
			return FMath::IsFinite(Value.X) && FMath::IsFinite(Value.Y) && FMath::IsFinite(Value.Z);
		}

		bool IsFiniteSplinePoint(const FSplinePointData& Point)
		{
			return IsFiniteVector(Point.Location)
				&& IsFiniteVector(Point.ArriveTangent)
				&& IsFiniteVector(Point.LeaveTangent);
		}

		bool IsUnitScaleTransform(const FTransform& Transform)
		{
			return !Transform.ContainsNaN()
				&& IsFiniteVector(Transform.GetLocation())
				&& IsFiniteVector(Transform.GetScale3D())
				&& Transform.GetScale3D().Equals(FVector::OneVector, KINDA_SMALL_NUMBER);
		}

		bool IsAlignedWithin(const FVector& First, const FVector& Second, const float ToleranceDegrees)
		{
			const FVector FirstDirection = First.GetSafeNormal();
			const FVector SecondDirection = Second.GetSafeNormal();
			if (FirstDirection.IsNearlyZero() || SecondDirection.IsNearlyZero())
			{
				return false;
			}
			return FVector::DotProduct(FirstDirection, SecondDirection) >= FMath::Cos(FMath::DegreesToRadians(ToleranceDegrees));
		}
	}

	bool StraightenMendTangents(
		TArray<FSplinePointData>& Incoming,
		const FTransform& IncomingTransform,
		TArray<FSplinePointData>& Outgoing,
		const FTransform& OutgoingTransform,
		bool* bOutGradeMismatch)
	{
		using namespace MendGeometry;
		if (bOutGradeMismatch != nullptr)
		{
			*bOutGradeMismatch = false;
		}

		if (Incoming.Num() < 2 || Outgoing.Num() < 2
			|| !IsUnitScaleTransform(IncomingTransform)
			|| !IsUnitScaleTransform(OutgoingTransform))
		{
			return false;
		}

		for (const FSplinePointData& Point : Incoming)
		{
			if (!IsFiniteSplinePoint(Point))
			{
				return false;
			}
		}
		for (const FSplinePointData& Point : Outgoing)
		{
			if (!IsFiniteSplinePoint(Point))
			{
				return false;
			}
		}

		const int32 IncomingSeamIndex = Incoming.Num() - 1;
		const FVector IncomingSeam = IncomingTransform.TransformPosition(Incoming[IncomingSeamIndex].Location);
		const FVector OutgoingSeam = OutgoingTransform.TransformPosition(Outgoing[0].Location);
		if (!IsFiniteVector(IncomingSeam) || !IsFiniteVector(OutgoingSeam)
			|| FVector::Distance(IncomingSeam, OutgoingSeam) > SeamLocationToleranceCm)
		{
			return false;
		}

		const FVector IncomingFlank = IncomingTransform.TransformPosition(Incoming[IncomingSeamIndex - 1].Location);
		const FVector OutgoingFlank = OutgoingTransform.TransformPosition(Outgoing[1].Location);
		const FVector IncomingChord = IncomingSeam - IncomingFlank;
		const FVector OutgoingChord = OutgoingFlank - OutgoingSeam;
		const FVector FlankLine = OutgoingFlank - IncomingFlank;
		if (!IsFiniteVector(IncomingFlank) || !IsFiniteVector(OutgoingFlank)
			|| !IsFiniteVector(IncomingChord) || !IsFiniteVector(OutgoingChord) || !IsFiniteVector(FlankLine)
			|| IncomingChord.Size() < MinSpanLengthCm || OutgoingChord.Size() < MinSpanLengthCm
			|| FlankLine.Size() < MinSpanLengthCm)
		{
			return false;
		}

		const FVector IncomingSeamArrive = IncomingTransform.TransformVector(Incoming[IncomingSeamIndex].ArriveTangent);
		const FVector OutgoingSeamLeave = OutgoingTransform.TransformVector(Outgoing[0].LeaveTangent);
		const FVector IncomingFlankLeave = IncomingTransform.TransformVector(Incoming[IncomingSeamIndex - 1].LeaveTangent);
		const FVector OutgoingFlankArrive = OutgoingTransform.TransformVector(Outgoing[1].ArriveTangent);
		if (!IsFiniteVector(IncomingSeamArrive) || !IsFiniteVector(OutgoingSeamLeave)
			|| !IsFiniteVector(IncomingFlankLeave) || !IsFiniteVector(OutgoingFlankArrive)
			|| IncomingSeamArrive.IsNearlyZero() || OutgoingSeamLeave.IsNearlyZero()
			|| FVector::DotProduct(IncomingSeamArrive.GetSafeNormal(), IncomingChord.GetSafeNormal())
				< FMath::Cos(FMath::DegreesToRadians(MaxForwardTangentAngleDegrees))
			|| FVector::DotProduct(OutgoingSeamLeave.GetSafeNormal(), OutgoingChord.GetSafeNormal())
				< FMath::Cos(FMath::DegreesToRadians(MaxForwardTangentAngleDegrees))
			|| !IsAlignedWithin(IncomingFlankLeave, IncomingChord, FlankCurveToleranceDegrees)
			|| !IsAlignedWithin(OutgoingFlankArrive, OutgoingChord, FlankCurveToleranceDegrees))
		{
			return false;
		}

		if (!IsAlignedWithin(IncomingChord, OutgoingChord, DirectionToleranceDegrees))
		{
			const FVector IncomingPlanar(IncomingChord.X, IncomingChord.Y, 0.0f);
			const FVector OutgoingPlanar(OutgoingChord.X, OutgoingChord.Y, 0.0f);
			if (bOutGradeMismatch != nullptr && IsAlignedWithin(IncomingPlanar, OutgoingPlanar, DirectionToleranceDegrees))
			{
				const float IncomingPitch = FMath::Atan2(IncomingChord.Z, IncomingPlanar.Size());
				const float OutgoingPitch = FMath::Atan2(OutgoingChord.Z, OutgoingPlanar.Size());
				*bOutGradeMismatch = FMath::Abs(IncomingPitch - OutgoingPitch) > FMath::DegreesToRadians(DirectionToleranceDegrees);
			}
			return false;
		}

		const FVector TargetDirection = FlankLine.GetSafeNormal();
		const bool bIncomingNeedsCorrection = !IncomingSeamArrive.GetSafeNormal().Equals(TargetDirection, KINDA_SMALL_NUMBER);
		const bool bOutgoingNeedsCorrection = !OutgoingSeamLeave.GetSafeNormal().Equals(TargetDirection, KINDA_SMALL_NUMBER);
		if (!bIncomingNeedsCorrection && !bOutgoingNeedsCorrection)
		{
			return false;
		}

		const float IncomingMagnitude = IncomingSeamArrive.Size();
		const float OutgoingMagnitude = OutgoingSeamLeave.Size();
		Incoming[IncomingSeamIndex].ArriveTangent = IncomingTransform.InverseTransformVector(TargetDirection * IncomingMagnitude);
		Outgoing[0].LeaveTangent = OutgoingTransform.InverseTransformVector(TargetDirection * OutgoingMagnitude);
		return true;
	}
}
