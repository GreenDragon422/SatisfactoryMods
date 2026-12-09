#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "PathFinderMendGeometry.h"

namespace PathFinder::RouteMaintenance::MendTests
{
	FSplinePointData MakeLocalPoint(const FVector& WorldLocation, const FVector& WorldArrive, const FVector& WorldLeave, const FTransform& Transform)
	{
		return FSplinePointData(
			Transform.InverseTransformPosition(WorldLocation),
			Transform.InverseTransformVector(WorldArrive),
			Transform.InverseTransformVector(WorldLeave));
	}

	bool ArePointArraysEqual(const TArray<FSplinePointData>& Left, const TArray<FSplinePointData>& Right)
	{
		if (Left.Num() != Right.Num())
		{
			return false;
		}
		for (int32 Index = 0; Index < Left.Num(); ++Index)
		{
			if (!Left[Index].Location.Equals(Right[Index].Location, KINDA_SMALL_NUMBER)
				|| !Left[Index].ArriveTangent.Equals(Right[Index].ArriveTangent, KINDA_SMALL_NUMBER)
				|| !Left[Index].LeaveTangent.Equals(Right[Index].LeaveTangent, KINDA_SMALL_NUMBER))
			{
				return false;
			}
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderMendStraightensSameGradeSeamTest,
	"PathFinder.RouteMaintenance.MendStraightensSameGradeSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPathFinderMendStraightensSameGradeSeamTest::RunTest(const FString& Parameters)
{
	using namespace PathFinder::RouteMaintenance::MendTests;

	const FVector FlankStart(0.0f, 0.0f, 0.0f);
	const FVector Seam(100.0f, 0.0f, 50.0f);
	const FVector FlankEnd(200.0f, 0.0f, 100.0f);
	const FVector GradeDirection = (FlankEnd - FlankStart).GetSafeNormal();
	const FTransform IncomingTransform(FRotator(0.0f, 31.0f, 0.0f), FVector(450.0f, -90.0f, 22.0f));
	const FTransform OutgoingTransform(FRotator(0.0f, -17.0f, 0.0f), FVector(-210.0f, 640.0f, -35.0f));

	TArray<FSplinePointData> Incoming = {
		MakeLocalPoint(FlankStart, FVector::ZeroVector, GradeDirection * 100.0f, IncomingTransform),
		MakeLocalPoint(Seam, FVector(100.0f, 0.0f, 0.0f), FVector(4.0f, 1.0f, 0.0f), IncomingTransform)
	};
	TArray<FSplinePointData> Outgoing = {
		MakeLocalPoint(Seam + FVector(0.2f, 0.0f, 0.0f), FVector(3.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), OutgoingTransform),
		MakeLocalPoint(FlankEnd, GradeDirection * 100.0f, FVector::ZeroVector, OutgoingTransform)
	};
	const TArray<FSplinePointData> OriginalIncoming = Incoming;
	const TArray<FSplinePointData> OriginalOutgoing = Outgoing;

	TestTrue(TEXT("The aligned 50% grade seam is corrected across actor transforms"),
		PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, IncomingTransform, Outgoing, OutgoingTransform));
	const FVector CorrectedIncoming = IncomingTransform.TransformVector(Incoming.Last().ArriveTangent);
	const FVector CorrectedOutgoing = OutgoingTransform.TransformVector(Outgoing[0].LeaveTangent);
	TestTrue(TEXT("Incoming seam tangent follows the flanking world-space grade"), CorrectedIncoming.GetSafeNormal().Equals(GradeDirection, 0.0001f));
	TestTrue(TEXT("Outgoing seam tangent follows the flanking world-space grade"), CorrectedOutgoing.GetSafeNormal().Equals(GradeDirection, 0.0001f));
	TestTrue(TEXT("Incoming seam tangent magnitude is preserved"), FMath::IsNearlyEqual(CorrectedIncoming.Size(), OriginalIncoming.Last().ArriveTangent.Size(), 0.01f));
	TestTrue(TEXT("Outgoing seam tangent magnitude is preserved"), FMath::IsNearlyEqual(CorrectedOutgoing.Size(), OriginalOutgoing[0].LeaveTangent.Size(), 0.01f));

	Incoming.Last().ArriveTangent = OriginalIncoming.Last().ArriveTangent;
	Incoming.Last().LeaveTangent = OriginalIncoming.Last().LeaveTangent;
	Outgoing[0].ArriveTangent = OriginalOutgoing[0].ArriveTangent;
	Outgoing[0].LeaveTangent = OriginalOutgoing[0].LeaveTangent;
	TestTrue(TEXT("All incoming positions and unaffected tangents are preserved"), ArePointArraysEqual(Incoming, OriginalIncoming));
	TestTrue(TEXT("All outgoing positions and unaffected tangents are preserved"), ArePointArraysEqual(Outgoing, OriginalOutgoing));

	TestTrue(TEXT("Restoring the original seam reproduces the correction"),
		PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, IncomingTransform, Outgoing, OutgoingTransform));
	const TArray<FSplinePointData> CorrectedIncomingSnapshot = Incoming;
	const TArray<FSplinePointData> CorrectedOutgoingSnapshot = Outgoing;
	TestFalse(TEXT("Repeating Mend after correction reports no change"),
		PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, IncomingTransform, Outgoing, OutgoingTransform));
	TestTrue(TEXT("Second Mend leaves incoming data unchanged"), ArePointArraysEqual(Incoming, CorrectedIncomingSnapshot));
	TestTrue(TEXT("Second Mend leaves outgoing data unchanged"), ArePointArraysEqual(Outgoing, CorrectedOutgoingSnapshot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderMendStraightensContinuousGradesTest,
	"PathFinder.RouteMaintenance.MendStraightensContinuousGrades",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPathFinderMendStraightensContinuousGradesTest::RunTest(const FString& Parameters)
{
	using namespace PathFinder::RouteMaintenance::MendTests;

	struct FGradeCase
	{
		const TCHAR* Label;
		float RiseCm;
		float RunCm;
	};
	const FGradeCase GradeCases[] = {
		{ TEXT("100 cm rise over 100 cm run"), 100.0f, 100.0f },
		{ TEXT("100 cm rise over 250 cm run"), 100.0f, 250.0f },
		{ TEXT("170 cm rise over 170 cm run"), 170.0f, 170.0f },
		{ TEXT("200 cm rise over 200 cm run"), 200.0f, 200.0f },
		{ TEXT("400 cm rise over 400 cm run"), 400.0f, 400.0f },
		{ TEXT("235 cm descending over 235 cm run"), -235.0f, 235.0f },
		{ TEXT("10 cm shallow rise over 1000 cm run"), 10.0f, 1000.0f }
	};

	const FVector FirstRunDirection = FVector(100.0f, 0.0f, 100.0f).GetSafeNormal();
	const FVector LongerRunDirection = FVector(250.0f, 0.0f, 100.0f).GetSafeNormal();
	TestFalse(TEXT("The same rise over a distinct run produces a distinct travel direction"),
		FirstRunDirection.Equals(LongerRunDirection, KINDA_SMALL_NUMBER));

	for (const FGradeCase& GradeCase : GradeCases)
	{
		const FVector FlankStart(0.0f, 0.0f, 0.0f);
		const FVector Seam(GradeCase.RunCm, 0.0f, GradeCase.RiseCm);
		const FVector FlankEnd(GradeCase.RunCm * 2.0f, 0.0f, GradeCase.RiseCm * 2.0f);
		const FVector TravelDirection = (FlankEnd - FlankStart).GetSafeNormal();
		TArray<FSplinePointData> Incoming = {
			FSplinePointData(FlankStart, FVector::ZeroVector, TravelDirection * 100.0f),
			FSplinePointData(Seam, FVector(GradeCase.RunCm, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f))
		};
		TArray<FSplinePointData> Outgoing = {
			FSplinePointData(Seam, FVector(100.0f, 0.0f, 0.0f), FVector(GradeCase.RunCm, 0.0f, 0.0f)),
			FSplinePointData(FlankEnd, TravelDirection * 100.0f, FVector::ZeroVector)
		};

		const FString Description(GradeCase.Label);
		TestTrue(*FString::Printf(TEXT("%s seam is corrected"), *Description),
			PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, FTransform::Identity, Outgoing, FTransform::Identity));
		TestTrue(*FString::Printf(TEXT("%s incoming seam tangent follows normalized 3D travel"), *Description),
			Incoming.Last().ArriveTangent.GetSafeNormal().Equals(TravelDirection, 0.0001f));
		TestTrue(*FString::Printf(TEXT("%s outgoing seam tangent follows normalized 3D travel"), *Description),
			Outgoing[0].LeaveTangent.GetSafeNormal().Equals(TravelDirection, 0.0001f));

		const TArray<FSplinePointData> CorrectedIncoming = Incoming;
		const TArray<FSplinePointData> CorrectedOutgoing = Outgoing;
		TestFalse(*FString::Printf(TEXT("%s second Mend pass reports no change"), *Description),
			PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, FTransform::Identity, Outgoing, FTransform::Identity));
		TestTrue(*FString::Printf(TEXT("%s second pass leaves incoming data unchanged"), *Description),
			ArePointArraysEqual(Incoming, CorrectedIncoming));
		TestTrue(*FString::Printf(TEXT("%s second pass leaves outgoing data unchanged"), *Description),
			ArePointArraysEqual(Outgoing, CorrectedOutgoing));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderMendPreservesFlatSeamTest,
	"PathFinder.RouteMaintenance.MendPreservesFlatSeam",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPathFinderMendPreservesFlatSeamTest::RunTest(const FString& Parameters)
{
	using namespace PathFinder::RouteMaintenance::MendTests;

	TArray<FSplinePointData> Incoming = {
		FSplinePointData(FVector(0.0f, 0.0f, 0.0f), FVector::ZeroVector, FVector(100.0f, 0.0f, 0.0f)),
		FSplinePointData(FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f))
	};
	TArray<FSplinePointData> Outgoing = {
		FSplinePointData(FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f)),
		FSplinePointData(FVector(200.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector::ZeroVector)
	};
	const TArray<FSplinePointData> OriginalIncoming = Incoming;
	const TArray<FSplinePointData> OriginalOutgoing = Outgoing;

	TestFalse(TEXT("A straight flat seam is already correct"), PathFinder::RouteMaintenance::StraightenMendTangents(
		Incoming, FTransform::Identity, Outgoing, FTransform::Identity));
	TestTrue(TEXT("Flat seam leaves incoming data untouched"), ArePointArraysEqual(Incoming, OriginalIncoming));
	TestTrue(TEXT("Flat seam leaves outgoing data untouched"), ArePointArraysEqual(Outgoing, OriginalOutgoing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderMendPreservesIntentionalBreaksTest,
	"PathFinder.RouteMaintenance.MendPreservesIntentionalBreaks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPathFinderMendPreservesIntentionalBreaksTest::RunTest(const FString& Parameters)
{
	using namespace PathFinder::RouteMaintenance::MendTests;

	const FTransform Identity = FTransform::Identity;
	TArray<FSplinePointData> Incoming = {
		FSplinePointData(FVector(0.0f, 0.0f, 0.0f), FVector::ZeroVector, FVector(100.0f, 0.0f, 0.0f)),
		FSplinePointData(FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f))
	};
	TArray<FSplinePointData> CornerOutgoing = {
		FSplinePointData(FVector(100.0f, 0.0f, 0.0f), FVector(0.0f, 100.0f, 0.0f), FVector(0.0f, 100.0f, 0.0f)),
		FSplinePointData(FVector(100.0f, 100.0f, 0.0f), FVector(0.0f, 100.0f, 0.0f), FVector::ZeroVector)
	};
	const TArray<FSplinePointData> OriginalIncoming = Incoming;
	const TArray<FSplinePointData> OriginalCornerOutgoing = CornerOutgoing;
	TestFalse(TEXT("An intentional corner is rejected"), PathFinder::RouteMaintenance::StraightenMendTangents(
		Incoming, Identity, CornerOutgoing, Identity));
	TestTrue(TEXT("Corner rejection preserves both arrays"), ArePointArraysEqual(Incoming, OriginalIncoming)
		&& ArePointArraysEqual(CornerOutgoing, OriginalCornerOutgoing));

	TArray<FSplinePointData> GradeIncoming = {
		FSplinePointData(FVector(0.0f, 0.0f, 0.0f), FVector::ZeroVector, FVector(100.0f, 0.0f, 50.0f)),
		FSplinePointData(FVector(100.0f, 0.0f, 50.0f), FVector(100.0f, 0.0f, 50.0f), FVector(100.0f, 0.0f, 50.0f))
	};
	TArray<FSplinePointData> GradeOutgoing = {
		FSplinePointData(FVector(100.0f, 0.0f, 50.0f), FVector(100.0f, 0.0f, 0.0f), FVector(100.0f, 0.0f, 0.0f)),
		FSplinePointData(FVector(200.0f, 0.0f, 50.0f), FVector(100.0f, 0.0f, 0.0f), FVector::ZeroVector)
	};
	const TArray<FSplinePointData> OriginalGradeIncoming = GradeIncoming;
	const TArray<FSplinePointData> OriginalGradeOutgoing = GradeOutgoing;
	TestFalse(TEXT("An intentional grade break is rejected"), PathFinder::RouteMaintenance::StraightenMendTangents(
		GradeIncoming, Identity, GradeOutgoing, Identity));
	TestTrue(TEXT("Grade break rejection preserves both arrays"), ArePointArraysEqual(GradeIncoming, OriginalGradeIncoming)
		&& ArePointArraysEqual(GradeOutgoing, OriginalGradeOutgoing));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderMendGradeMismatchClassificationTest,
	"PathFinder.RouteMaintenance.MendGradeMismatchClassification",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPathFinderMendGradeMismatchClassificationTest::RunTest(const FString& Parameters)
{
	using namespace PathFinder::RouteMaintenance::MendTests;
	const FTransform Identity = FTransform::Identity;
	const FVector IncomingChord(100.0f, 0.0f, 7.7f);
	const FVector OutgoingChord(100.0f, 0.0f, -26.9f);
	TArray<FSplinePointData> Incoming = {
		FSplinePointData(FVector::ZeroVector, FVector::ZeroVector, IncomingChord),
		FSplinePointData(IncomingChord, IncomingChord, IncomingChord)
	};
	TArray<FSplinePointData> Outgoing = {
		FSplinePointData(IncomingChord, OutgoingChord, OutgoingChord),
		FSplinePointData(IncomingChord + OutgoingChord, OutgoingChord, FVector::ZeroVector)
	};
	const TArray<FSplinePointData> OriginalIncoming = Incoming;
	const TArray<FSplinePointData> OriginalOutgoing = Outgoing;
	bool bGradeMismatch = false;
	TestFalse(TEXT("Opposite grades are not straightened"), PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, Identity, Outgoing, Identity, &bGradeMismatch));
	TestTrue(TEXT("Opposite signed grades identify a grade mismatch"), bGradeMismatch);
	TestTrue(TEXT("A grade mismatch preserves both paths"), ArePointArraysEqual(Incoming, OriginalIncoming) && ArePointArraysEqual(Outgoing, OriginalOutgoing));
	Outgoing[0].Location += FVector(0.0f, 0.0f, 2.0f);
	bGradeMismatch = true;
	PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, Identity, Outgoing, Identity, &bGradeMismatch);
	TestFalse(TEXT("A disconnected seam is not reported as a grade mismatch"), bGradeMismatch);
	Outgoing = OriginalOutgoing;
	Outgoing[1].Location = IncomingChord + FVector(0.0f, 100.0f, -26.9f);
	Outgoing[0].LeaveTangent = FVector(0.0f, 100.0f, -26.9f);
	Outgoing[1].ArriveTangent = Outgoing[0].LeaveTangent;
	bGradeMismatch = true;
	PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, Identity, Outgoing, Identity, &bGradeMismatch);
	TestFalse(TEXT("A planar corner is not reported as a grade mismatch"), bGradeMismatch);
	Outgoing = OriginalOutgoing;
	Outgoing[1].ArriveTangent = -OutgoingChord;
	bGradeMismatch = true;
	PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, Identity, Outgoing, Identity, &bGradeMismatch);
	TestFalse(TEXT("A curved flank is not reported as a grade mismatch"), bGradeMismatch);
	Outgoing = OriginalOutgoing;
	Outgoing[1].Location = IncomingChord + IncomingChord;
	Outgoing[0].LeaveTangent = IncomingChord;
	Outgoing[1].ArriveTangent = IncomingChord;
	bGradeMismatch = true;
	PathFinder::RouteMaintenance::StraightenMendTangents(Incoming, Identity, Outgoing, Identity, &bGradeMismatch);
	TestFalse(TEXT("An already aligned grade is not reported as a mismatch"), bGradeMismatch);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
