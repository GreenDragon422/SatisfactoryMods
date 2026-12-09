#include "PathFinderRouteMaintenanceDiagnostics.h"
#include "Dom/JsonObject.h"
#include "Misc/CommandLine.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
	FString FormatPlannedCutOffsets(const TArray<float>& CutOffsets)
	{
		FString Result = TEXT("[");
		for (int32 CutIndex = 0; CutIndex < CutOffsets.Num(); ++CutIndex)
		{
			if (CutIndex > 0)
			{
				Result += TEXT(", ");
			}
			Result += FString::Printf(TEXT("%.2f"), CutOffsets[CutIndex]);
		}
		Result += TEXT("]");
		return Result;
	}

	FString FormatContactIntervals(const TArray<FPathFinderMinimizeContactInterval>& Intervals)
	{
		FString Result = TEXT("[");
		for (int32 IntervalIndex = 0; IntervalIndex < Intervals.Num(); ++IntervalIndex)
		{
			if (IntervalIndex > 0) { Result += TEXT(", "); }
			Result += FString::Printf(TEXT("[%.2f, %.2f]"), Intervals[IntervalIndex].StartDistance, Intervals[IntervalIndex].EndDistance);
		}
		Result += TEXT("]");
		return Result;
	}

	bool ReplayFixture(
		FAutomationTestBase& Test,
		const FPathFinderMinimizeDiagnosticFixture& Fixture,
		const FString& FixtureDescription)
	{
		FPathFinderMinimizeDiagnosticReplay Replay;
		const bool bReplayCompleted = FPathFinderRouteMaintenanceDiagnostics::ReplayMinimizeFixture(Fixture, Replay);
		Test.TestTrue(*FString::Printf(TEXT("%s reaches the current geometry replay"), *FixtureDescription), bReplayCompleted);
		if (!bReplayCompleted)
		{
			return false;
		}
		const FString PlannedCutOffsets = FormatPlannedCutOffsets(Replay.PlannedCutOffsets);
		const FString ContactIntervals = FormatContactIntervals(Replay.ContactIntervals);
		Test.AddInfo(FString::Printf(
			TEXT("%s replay: sourceCurveLength=%.2f geometryContact=%s contactIntervals=%s overlapBounds=[%.2f, %.2f] partitionAccepted=%s plannedCutOffsets=%s routeGeometryMutated=false detail=%s"),
			*FixtureDescription,
			Fixture.GreenLength,
			Replay.bGeometryContact ? TEXT("true") : TEXT("false"),
			*ContactIntervals,
			Replay.OverlapStart,
			Replay.OverlapEnd,
			Replay.bPlannerAccepted ? TEXT("true") : TEXT("false"),
			*PlannedCutOffsets,
			*Replay.FailureReason));
		if (Fixture.bHasExpectedGeometryContact)
		{
			Test.TestEqual(*FString::Printf(TEXT("%s geometry contact matches the fixture expectation"), *FixtureDescription), Replay.bGeometryContact, Fixture.bExpectedGeometryContact);
		}
		if (Fixture.bHasExpectedPlannerAcceptance)
		{
			Test.TestEqual(*FString::Printf(TEXT("%s planner outcome matches the fixture expectation"), *FixtureDescription), Replay.bPlannerAccepted, Fixture.bExpectedPlannerAcceptance);
		}
		Test.TestTrue(*FString::Printf(TEXT("%s replay reports a bounded source-distance cut plan"), *FixtureDescription), Replay.PlannedCutOffsets.Num() <= 64);
		Test.TestEqual(*FString::Printf(TEXT("%s rejected replay reports zero planned cut offsets"), *FixtureDescription), Replay.bPlannerAccepted ? 1 : 0, Replay.PlannedCutOffsets.Num() > 0 ? 1 : 0);
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceActionSnapshotFormattingTest,
	"PathFinder.Diagnostics.ActionSnapshotFormatting",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceActionSnapshotFormattingTest::RunTest(const FString& Parameters)
{
	FPathFinderRouteMaintenanceActionSnapshot Snapshot;
	Snapshot.SegmentId = TEXT("Segment_A");
	Snapshot.StartNodeId = TEXT("Node_Start");
	Snapshot.EndNodeId = TEXT("Node_End");
	Snapshot.NodeId = TEXT("Node_Merge");
	Snapshot.ArrivingSegmentId = TEXT("Segment_In");
	Snapshot.LeavingSegmentId = TEXT("Segment_Out");
	Snapshot.SegmentLength = 1200.0f;
	Snapshot.MinimumLength = 500.0f;
	Snapshot.MaximumLength = 10000.0f;
	Snapshot.RequestDistanceAlongSpline = 600.0f;
	Snapshot.bSegmentWasJunction = true;
	const FString Detail = FPathFinderRouteMaintenanceDiagnostics::FormatActionSnapshot(Snapshot);
	TestTrue(TEXT("Snapshot format includes immutable segment and limit data"),
		Detail.Contains(TEXT("snapshotSegment=Segment_A")) && Detail.Contains(TEXT("snapshotMinCm=500.000")));
	TestTrue(TEXT("Snapshot format includes immutable merge input metadata"),
		Detail.Contains(TEXT("snapshotNode=Node_Merge")) && Detail.Contains(TEXT("snapshotArriving=Segment_In"))
		&& Detail.Contains(TEXT("snapshotLeaving=Segment_Out")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceDiagnosticsFixtureRoundTripTest,
	"PathFinder.RouteMaintenance.DiagnosticsFixtureRoundTrip",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceDiagnosticsFixtureRoundTripTest::RunTest(const FString& Parameters)
{
	const FString BuiltinJson = FPathFinderRouteMaintenanceDiagnostics::BuildBuiltinMinimizeFixtureJson();
	FPathFinderMinimizeDiagnosticFixture Fixture;
	FString FailureReason;
	const bool bLoaded = TestTrue(
		TEXT("The built-in minimize fixture loads without a world"),
		FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixture(
			FPathFinderRouteMaintenanceDiagnostics::BuildBuiltinMinimizeFixtureJson(), Fixture, FailureReason));
	if (!bLoaded)
	{
		AddError(FString::Printf(TEXT("Built-in fixture parse detail: %s"), *FailureReason));
		return false;
	}
	AddInfo(TEXT("Built-in fixture only: this verifies the parser and current pure geometry/trim algorithms without a runtime capture."));
	const bool bReplayPassed = ReplayFixture(*this, Fixture, TEXT("Built-in fixture"));

	const FString FixtureDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"));
	TestTrue(TEXT("The fixture round-trip directory is available"), IFileManager::Get().MakeDirectory(*FixtureDirectory, true));
	const FString FixturePath = FPaths::Combine(
		FixtureDirectory,
		FString::Printf(TEXT("PathFinderBuiltinMinimizeFixture_%s.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	bool bFixtureFileCreated = false;
	const bool bSaved = FFileHelper::SaveStringToFile(BuiltinJson, *FixturePath);
	TestTrue(TEXT("The built-in fixture saves to a unique automation file"), bSaved && !FPaths::IsRelative(FixturePath));
	if (bSaved)
	{
		bFixtureFileCreated = true;
		FPathFinderMinimizeDiagnosticFixture FileFixture;
		FString FileFailureReason;
		const bool bFileLoaded = TestTrue(
			TEXT("The public fixture file loader replays the saved built-in fixture"),
			FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(FixturePath, FileFixture, FileFailureReason));
		if (!bFileLoaded)
		{
			AddError(FString::Printf(TEXT("Built-in fixture file parse detail: %s"), *FileFailureReason));
		}
		else
		{
			ReplayFixture(*this, FileFixture, TEXT("Built-in fixture file"));
		}
	}
	if (bFixtureFileCreated)
	{
		IFileManager::Get().Delete(*FixturePath, false, true, true);
	}

	const FString PreservationFixturePath = FPaths::Combine(
		FixtureDirectory,
		FString::Printf(TEXT("PathFinderReplayableFixture_%s.json"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	FString StoreFailureReason;
	const bool bStoredBuiltinFixture = TestTrue(
		TEXT("The production replayable-fixture store accepts a complete built-in capture"),
		FPathFinderRouteMaintenanceDiagnostics::TryStoreReplayableFixture(BuiltinJson, PreservationFixturePath, StoreFailureReason));
	if (!bStoredBuiltinFixture)
	{
		AddError(FString::Printf(TEXT("Replayable fixture store detail: %s"), *StoreFailureReason));
	}
	else
	{
		FString PreservedJson;
		TestTrue(TEXT("The stored complete fixture bytes are readable before an incomplete candidate"), FFileHelper::LoadFileToString(PreservedJson, *PreservationFixturePath));
		FPathFinderMinimizeDiagnosticFixture PreservedFixture;
		FString PreservedFailureReason;
		const bool bStoredFixtureLoads = TestTrue(
			TEXT("The stored complete fixture is readable before an incomplete candidate"),
			FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(PreservationFixturePath, PreservedFixture, PreservedFailureReason));
		const FString IncompleteCandidate = TEXT("{\"schemaVersion\":1,\"mode\":\"minimize\"}");
		FString IncompleteFailureReason;
		TestFalse(
			TEXT("The production replayable-fixture store rejects an incomplete early-failure candidate"),
			FPathFinderRouteMaintenanceDiagnostics::TryStoreReplayableFixture(IncompleteCandidate, PreservationFixturePath, IncompleteFailureReason));
		FPathFinderMinimizeDiagnosticFixture StillPreservedFixture;
		FString StillPreservedFailureReason;
		FString StillPreservedJson;
		TestTrue(TEXT("The preserved complete fixture bytes remain readable after the rejected candidate"), FFileHelper::LoadFileToString(StillPreservedJson, *PreservationFixturePath));
		const bool bStillPreserved = TestTrue(
			TEXT("The previous complete fixture remains readable after the rejected candidate"),
			FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(PreservationFixturePath, StillPreservedFixture, StillPreservedFailureReason));
		if (bStoredFixtureLoads && bStillPreserved)
		{
			TestEqual(TEXT("The rejected candidate leaves the original fixture bytes unchanged"), StillPreservedJson, PreservedJson);
			TestEqual(TEXT("The rejected candidate leaves the original geometry sample count intact"), StillPreservedFixture.Green.Samples.Num(), PreservedFixture.Green.Samples.Num());
		}
		const FString OversizedCandidate = FString::ChrN(2 * 1024 * 1024 + 1, TEXT(' '));
		FString OversizedFailureReason;
		TestFalse(
			TEXT("The production replayable-fixture store rejects an oversized candidate before writing"),
			FPathFinderRouteMaintenanceDiagnostics::TryStoreReplayableFixture(OversizedCandidate, PreservationFixturePath, OversizedFailureReason));
		FPathFinderMinimizeDiagnosticFixture StillPreservedAfterOversizedFixture;
		FString StillPreservedAfterOversizedFailureReason;
		FString StillPreservedAfterOversizedJson;
		TestTrue(
			TEXT("The preserved complete fixture bytes remain readable after the oversized candidate"),
			FFileHelper::LoadFileToString(StillPreservedAfterOversizedJson, *PreservationFixturePath));
		const bool bStillPreservedAfterOversized = TestTrue(
			TEXT("The previous complete fixture remains readable after the oversized candidate"),
			FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(PreservationFixturePath, StillPreservedAfterOversizedFixture, StillPreservedAfterOversizedFailureReason));
		if (bStillPreservedAfterOversized)
		{
			TestEqual(TEXT("The oversized candidate leaves the original fixture bytes unchanged"), StillPreservedAfterOversizedJson, PreservedJson);
		}
	}
	IFileManager::Get().Delete(*PreservationFixturePath, false, true, true);

	TSharedPtr<FJsonObject> NoContactRoot;
	const TSharedRef<TJsonReader<>> NoContactReader = TJsonReaderFactory<>::Create(BuiltinJson);
	if (TestTrue(TEXT("The no-contact replay mutation source parses"), FJsonSerializer::Deserialize(NoContactReader, NoContactRoot) && NoContactRoot.IsValid()))
	{
		const TArray<TSharedPtr<FJsonValue>>* Counterparts = nullptr;
		if (TestTrue(TEXT("The no-contact replay mutation has a counterpart"), NoContactRoot->TryGetArrayField(TEXT("counterparts"), Counterparts) && Counterparts != nullptr && Counterparts->Num() > 0))
		{
			const TSharedPtr<FJsonObject> Counterpart = (*Counterparts)[0]->AsObject();
			const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
			if (TestTrue(TEXT("The no-contact replay mutation has counterpart samples"), Counterpart.IsValid() && Counterpart->TryGetArrayField(TEXT("sampledWorldPoints"), Samples) && Samples != nullptr))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Samples)
				{
					TSharedPtr<FJsonObject> Point = Value->AsObject();
					if (Point.IsValid())
					{
						Point->SetNumberField(TEXT("x"), Point->GetNumberField(TEXT("x")) + 100000.0);
					}
				}
				NoContactRoot->SetBoolField(TEXT("expectedGeometryContact"), false);
				NoContactRoot->SetBoolField(TEXT("expectedPlannerAcceptance"), false);
				FString NoContactJson;
				const TSharedRef<TJsonWriter<>> NoContactWriter = TJsonWriterFactory<>::Create(&NoContactJson);
				if (TestTrue(TEXT("The no-contact replay fixture serializes"), FJsonSerializer::Serialize(NoContactRoot.ToSharedRef(), NoContactWriter)))
				{
					FPathFinderMinimizeDiagnosticFixture NoContactFixture;
					FString NoContactFailureReason;
					if (TestTrue(TEXT("A complete geometry fixture with no contact still loads"), FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixture(NoContactJson, NoContactFixture, NoContactFailureReason)))
					{
						ReplayFixture(*this, NoContactFixture, TEXT("No-contact geometry fixture"));
					}
				}
			}
		}
	}
	return bReplayPassed;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceDiagnosticsMalformedFixtureTest,
	"PathFinder.RouteMaintenance.DiagnosticsMalformedFixtures",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceDiagnosticsMalformedFixtureTest::RunTest(const FString& Parameters)
{
	const FString BuiltinJson = FPathFinderRouteMaintenanceDiagnostics::BuildBuiltinMinimizeFixtureJson();
	FPathFinderMinimizeDiagnosticFixture InvalidFixture;
	FString InvalidFailureReason;
	TestFalse(TEXT("invalid JSON"), FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixture(TEXT("{\"schemaVersion\":"), InvalidFixture, InvalidFailureReason));
	auto CheckMutation = [this, &BuiltinJson](const TCHAR* Description, auto Mutate)
	{
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(BuiltinJson);
		if (!TestTrue(FString::Printf(TEXT("%s mutation source parses"), Description), FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid()))
		{
			return;
		}
		Mutate(*Root);
		FString Json;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
		if (!TestTrue(FString::Printf(TEXT("%s mutation serializes"), Description), FJsonSerializer::Serialize(Root.ToSharedRef(), Writer)))
		{
			return;
		}
		FPathFinderMinimizeDiagnosticFixture Fixture;
		FString FailureReason;
		TestFalse(Description, FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixture(Json, Fixture, FailureReason));
	};
	CheckMutation(TEXT("missing geometry"), [](FJsonObject& Root) { Root.RemoveField(TEXT("green")); });
	CheckMutation(TEXT("wrong vector size"), [](FJsonObject& Root)
	{
		const TSharedPtr<FJsonObject>* Green = nullptr;
		if (Root.TryGetObjectField(TEXT("green"), Green) && Green != nullptr)
		{
			const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
			if ((*Green)->TryGetArrayField(TEXT("sampledWorldPoints"), Samples) && Samples != nullptr && Samples->Num() > 0)
			{
				TSharedRef<FJsonObject> Sample = (*Samples)[0]->AsObject().ToSharedRef();
				Sample->RemoveField(TEXT("z"));
			}
		}
	});
	CheckMutation(TEXT("non-finite numeric represented as JSON string"), [](FJsonObject& Root) { Root.SetStringField(TEXT("greenLengthCm"), TEXT("NaN")); });
	CheckMutation(TEXT("negative sample distance"), [](FJsonObject& Root)
	{
		const TSharedPtr<FJsonObject>* Green = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
		if (Root.TryGetObjectField(TEXT("green"), Green) && Green != nullptr && (*Green)->TryGetArrayField(TEXT("sampledWorldPoints"), Samples) && Samples != nullptr && Samples->Num() > 0)
		{
			(*Samples)[0]->AsObject()->SetNumberField(TEXT("distanceCm"), -1.0);
		}
	});
	CheckMutation(TEXT("descending sample distances"), [](FJsonObject& Root)
	{
		const TSharedPtr<FJsonObject>* Green = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Samples = nullptr;
		if (Root.TryGetObjectField(TEXT("green"), Green) && Green != nullptr && (*Green)->TryGetArrayField(TEXT("sampledWorldPoints"), Samples) && Samples != nullptr && Samples->Num() > 1)
		{
			(*Samples)[1]->AsObject()->SetNumberField(TEXT("distanceCm"), 0.0);
		}
	});
	CheckMutation(TEXT("too many counterparts"), [](FJsonObject& Root)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (int32 Index = 0; Index < 33; ++Index) Values.Add(MakeShared<FJsonValueNull>());
		Root.SetArrayField(TEXT("counterparts"), Values);
	});
	CheckMutation(TEXT("too many samples"), [](FJsonObject& Root)
	{
		const TSharedPtr<FJsonObject>* Green = nullptr;
		if (Root.TryGetObjectField(TEXT("green"), Green) && Green != nullptr)
		{
			TArray<TSharedPtr<FJsonValue>> Values;
			for (int32 Index = 0; Index < 4097; ++Index) Values.Add(MakeShared<FJsonValueNull>());
			(*Green)->SetArrayField(TEXT("sampledWorldPoints"), Values);
		}
	});

	FPathFinderMinimizeDiagnosticFixture Fixture;
	FString FailureReason;
	TestFalse(TEXT("missing absolute fixture file"), FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(TEXT("C:/PathFinder2/does-not-exist.json"), Fixture, FailureReason));
	TestFalse(TEXT("relative fixture path is rejected"), FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(TEXT("PathFinder/does-not-exist.json"), Fixture, FailureReason));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FPathFinderRouteMaintenanceReplayCapturedMinimizeTest,
	"PathFinder.Diagnostics.ReplayCapturedMinimize",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FPathFinderRouteMaintenanceReplayCapturedMinimizeTest::RunTest(const FString& Parameters)
{
	FString FixturePath;
	if (!FParse::Value(FCommandLine::Get(), TEXT("PathFinderMinimizeFixture="), FixturePath))
	{
		AddError(TEXT("ReplayCapturedMinimize requires -PathFinderMinimizeFixture=<absolutePath>; no runtime capture was supplied."));
		return false;
	}
	FPathFinderMinimizeDiagnosticFixture Fixture;
	FString FailureReason;
	if (!TestTrue(
		TEXT("The selected runtime minimize capture loads as a bounded native fixture"),
		FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(FixturePath, Fixture, FailureReason)))
	{
		AddError(FString::Printf(TEXT("Runtime fixture parse detail: %s"), *FailureReason));
		return false;
	}
	FPathFinderMinimizeDiagnosticReplay Replay;
	if (!TestTrue(TEXT("The captured minimize geometry replays under the continuous-center SAT model"),
		FPathFinderRouteMaintenanceDiagnostics::ReplayMinimizeFixture(Fixture, Replay)))
	{
		AddError(FString::Printf(TEXT("Captured replay detail: %s"), *Replay.FailureReason));
		return false;
	}
	const bool bExpectCapturedPartition = FParse::Param(FCommandLine::Get(), TEXT("PathFinderExpectCapturedPartition"));
	if (bExpectCapturedPartition)
	{
		AddInfo(TEXT("Explicit captured partition-cut expectation overrides stored expectations."));
		TestTrue(TEXT("The captured route retains external geometry contact"), Replay.bGeometryContact);
		TestTrue(TEXT("The captured route plans one or two geometry-preserving partition cuts"),
			Replay.PlannedCutOffsets.Num() >= 1 && Replay.PlannedCutOffsets.Num() <= 2);
		TestTrue(TEXT("The captured route's corrected contact ends before the full green length"),
			Replay.OverlapEnd < Fixture.GreenLength - KINDA_SMALL_NUMBER);
		TestTrue(TEXT("The captured route's geometry-preserving partition plan is accepted"), Replay.bPlannerAccepted);
	}
	else
	{
		if (Fixture.bHasExpectedGeometryContact)
		{
			TestEqual(TEXT("The captured route geometry contact matches the fixture expectation"), Replay.bGeometryContact, Fixture.bExpectedGeometryContact);
		}
		if (Fixture.bHasExpectedPlannerAcceptance)
		{
			TestEqual(TEXT("The captured route planner outcome matches the fixture expectation"), Replay.bPlannerAccepted, Fixture.bExpectedPlannerAcceptance);
		}
	}
	AddInfo(FString::Printf(
		TEXT("Captured fixture replay: sourceCurveLength=%.2f geometryContact=%s overlapBounds=[%.2f, %.2f] partitionAccepted=%s plannedCutOffsets=%s routeGeometryMutated=false"),
		Fixture.GreenLength, Replay.bGeometryContact ? TEXT("true") : TEXT("false"), Replay.OverlapStart, Replay.OverlapEnd,
		Replay.bPlannerAccepted ? TEXT("true") : TEXT("false"), *FormatPlannedCutOffsets(Replay.PlannedCutOffsets)));
	return true;
}
