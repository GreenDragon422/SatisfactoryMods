#include "PathFinderRouteMaintenanceDiagnostics.h"

#include "PathFinderRouteMaintenance.h"

#include "Components/SplineComponent.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "HAL/PlatformTime.h"
#include "Misc/DateTime.h"
#include "UObject/UnrealType.h"
#include "WheeledVehicles/FGVehiclePathNode.h"
#include "WheeledVehicles/FGVehiclePathSegment.h"
#include "Containers/StringConv.h"

namespace PathFinder::RouteMaintenanceDiagnostics
{
	constexpr int64 MaximumLogBytes = 2 * 1024 * 1024;
	constexpr int64 MaximumFixtureBytes = 2 * 1024 * 1024;
	constexpr int32 MaximumCounterparts = 32;
	constexpr int32 MaximumSamples = 4096;
	constexpr float SampleSpacingCm = 100.0f;
	constexpr float MaximumCaptureCoordinateCm = 10000000.0f;

	FString GetLogPath()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs/PathFinderRouteMaintenance.log"));
	}

	FString GetFixturePath()
	{
		return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Logs/PathFinder-Minimize-Latest.json"));
	}

	FString GetSegmentId(const AFGVehiclePathSegment* Segment)
	{
		return Segment == nullptr ? TEXT("none") : Segment->GetFName().ToString();
	}

	FString GetNodeId(const AFGVehiclePathNode* Node)
	{
		return Node == nullptr ? TEXT("none") : Node->GetFName().ToString();
	}

	FString EscapeLogValue(FString Value, const int32 MaximumCharacters = 512)
	{
		Value.ReplaceInline(TEXT("\\"), TEXT("'"));
		Value.ReplaceInline(TEXT("\r"), TEXT(" "));
		Value.ReplaceInline(TEXT("\n"), TEXT(" "));
		return Value.Left(MaximumCharacters);
	}

	bool RotateLogIfNeeded(const FString& DiagnosticLogPath)
	{
		const int64 ExistingSize = IFileManager::Get().FileSize(*DiagnosticLogPath);
		if (ExistingSize <= 0)
		{
			return true;
		}
		const FString PreviousPath = DiagnosticLogPath + TEXT(".1");
		return IFileManager::Get().Move(*PreviousPath, *DiagnosticLogPath, true, true);
	}

	void AppendLogLine(const FString& Line)
	{
		const FString DiagnosticLogPath = GetLogPath();
		const FString Payload = Line + LINE_TERMINATOR;
		FTCHARToUTF8 Utf8Payload(*Payload);
		const int64 AppendBytes = Utf8Payload.Length();
		if (AppendBytes > MaximumLogBytes)
		{
			UE_LOG(LogTemp, Error, TEXT("PathFinder route diagnostics: line exceeds log size limit: %s"), *DiagnosticLogPath);
			return;
		}
		if (!IFileManager::Get().MakeDirectory(*FPaths::GetPath(DiagnosticLogPath), true))
		{
			UE_LOG(LogTemp, Error, TEXT("PathFinder route diagnostics: cannot create log directory: %s"), *DiagnosticLogPath);
			return;
		}
		const int64 ExistingSize = FMath::Max<int64>(0, IFileManager::Get().FileSize(*DiagnosticLogPath));
		if (ExistingSize + AppendBytes > MaximumLogBytes && !RotateLogIfNeeded(DiagnosticLogPath))
		{
			UE_LOG(LogTemp, Error, TEXT("PathFinder route diagnostics: cannot rotate log: %s"), *DiagnosticLogPath);
			return;
		}
		if (!FFileHelper::SaveStringToFile(Payload, *DiagnosticLogPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append))
		{
			UE_LOG(LogTemp, Error, TEXT("PathFinder route diagnostics: cannot append log: %s"), *DiagnosticLogPath);
		}
	}

	bool ReadLengthLimits(const AFGVehiclePathSegment* Segment, float& OutMinimum, float& OutMaximum)
	{
		OutMinimum = 0.0f;
		OutMaximum = 0.0f;
		UClass* const HologramClass = FPathFinderRouteMaintenance::ResolveEffectiveHologramClass(Segment);
		if (HologramClass == nullptr)
		{
			return false;
		}
		const UObject* const Cdo = HologramClass->GetDefaultObject();
		const FFloatProperty* const Minimum = FindFProperty<FFloatProperty>(HologramClass, TEXT("mMinPathLength"));
		const FFloatProperty* const Maximum = FindFProperty<FFloatProperty>(HologramClass, TEXT("mMaxPathLength"));
		if (Cdo == nullptr || Minimum == nullptr || Maximum == nullptr)
		{
			return false;
		}
		OutMinimum = Minimum->GetPropertyValue_InContainer(Cdo);
		OutMaximum = Maximum->GetPropertyValue_InContainer(Cdo);
		return FMath::IsFinite(OutMinimum) && FMath::IsFinite(OutMaximum);
	}

	bool ReadFiniteNumber(const TSharedPtr<FJsonObject>& Json, const TCHAR* FieldName, double& OutValue, FString& OutFailureReason)
	{
		double Number = 0.0;
		if (!Json.IsValid() || !Json->TryGetNumberField(FieldName, Number) || !FMath::IsFinite(Number)
			|| FMath::Abs(Number) > MaximumCaptureCoordinateCm)
		{
			OutFailureReason = FString::Printf(TEXT("Fixture field '%s' is missing, non-finite, or out of bounds."), FieldName);
			return false;
		}
		OutValue = Number;
		return true;
	}

	bool ReadFiniteNumber(const TSharedPtr<FJsonObject>& Json, const TCHAR* FieldName, float& OutValue, FString& OutFailureReason)
	{
		double Number = 0.0;
		if (!ReadFiniteNumber(Json, FieldName, Number, OutFailureReason)
			|| FMath::Abs(Number) > TNumericLimits<float>::Max())
		{
			if (OutFailureReason.IsEmpty())
			{
				OutFailureReason = FString::Printf(TEXT("Fixture field '%s' is missing, non-finite, or out of bounds."), FieldName);
			}
			return false;
		}
		OutValue = static_cast<float>(Number);
		if (!FMath::IsFinite(OutValue))
		{
			OutFailureReason = FString::Printf(TEXT("Fixture field '%s' is missing, non-finite, or out of bounds."), FieldName);
			return false;
		}
		return true;
	}

	bool TryLoadSegmentGeometry(
		const TSharedPtr<FJsonObject>& Json,
		FPathFinderMinimizeDiagnosticFixture::FSegmentGeometry& OutSegment,
		int32& InOutSampleCount,
		FString& OutFailureReason)
	{
		if (!ReadFiniteNumber(Json, TEXT("collisionExtentX"), OutSegment.VehicleExtents.X, OutFailureReason)
			|| !ReadFiniteNumber(Json, TEXT("collisionExtentY"), OutSegment.VehicleExtents.Y, OutFailureReason)
			|| !ReadFiniteNumber(Json, TEXT("collisionExtentZ"), OutSegment.VehicleExtents.Z, OutFailureReason)
			|| !ReadFiniteNumber(Json, TEXT("overlapVehicleSpacingCm"), OutSegment.OverlapVehicleSpacing, OutFailureReason)
			|| !ReadFiniteNumber(Json, TEXT("lengthCm"), OutSegment.Length, OutFailureReason))
		{
			return false;
		}
		if (OutSegment.VehicleExtents.GetAbs().SizeSquared() <= KINDA_SMALL_NUMBER
			|| OutSegment.OverlapVehicleSpacing < 0.0f || OutSegment.Length <= 0.0f)
		{
			OutFailureReason = TEXT("Fixture segment extents, spacing, or length is invalid.");
			return false;
		}
		const TArray<TSharedPtr<FJsonValue>>* SampleValues = nullptr;
		if (!Json->TryGetArrayField(TEXT("sampledWorldPoints"), SampleValues) || SampleValues == nullptr
			|| SampleValues->Num() < 2 || InOutSampleCount + SampleValues->Num() > MaximumSamples)
		{
			OutFailureReason = TEXT("Fixture sample count is outside the replay work budget.");
			return false;
		}
		OutSegment.Samples.Reset(SampleValues->Num());
		for (const TSharedPtr<FJsonValue>& SampleValue : *SampleValues)
		{
			const TSharedPtr<FJsonObject> Sample = SampleValue.IsValid() ? SampleValue->AsObject() : nullptr;
			FPathFinderMinimizeSplineSample& OutSample = OutSegment.Samples.AddDefaulted_GetRef();
			if (!ReadFiniteNumber(Sample, TEXT("distanceCm"), OutSample.DistanceAlongSpline, OutFailureReason)
				|| !ReadFiniteNumber(Sample, TEXT("x"), OutSample.Location.X, OutFailureReason)
				|| !ReadFiniteNumber(Sample, TEXT("y"), OutSample.Location.Y, OutFailureReason)
				|| !ReadFiniteNumber(Sample, TEXT("z"), OutSample.Location.Z, OutFailureReason)
				|| OutSample.DistanceAlongSpline < 0.0f
				|| OutSample.DistanceAlongSpline > OutSegment.Length + KINDA_SMALL_NUMBER
				|| (OutSegment.Samples.Num() > 1
					&& OutSample.DistanceAlongSpline <= OutSegment.Samples[OutSegment.Samples.Num() - 2].DistanceAlongSpline))
			{
				OutFailureReason = TEXT("Fixture sample distances are invalid or not strictly increasing.");
				return false;
			}
		}
		InOutSampleCount += SampleValues->Num();
		return true;
	}

	void AddSegmentSnapshot(const AFGVehiclePathSegment* Segment, TSharedRef<FJsonObject> Json, int32& InOutSampleCount)
	{
		Json->SetStringField(TEXT("id"), GetSegmentId(Segment));
		if (Segment == nullptr)
		{
			return;
		}
		Json->SetBoolField(TEXT("junctionBlock"), Segment->IsJunctionBlock());
		Json->SetStringField(TEXT("startNodeId"), GetNodeId(Segment->GetStartNode()));
		Json->SetStringField(TEXT("endNodeId"), GetNodeId(Segment->GetEndNode()));
		const auto CollisionExtent = Segment->CalculateLargestAllowedVehicleExtents().GetAbs();
		Json->SetNumberField(TEXT("collisionExtentX"), CollisionExtent.X);
		Json->SetNumberField(TEXT("collisionExtentY"), CollisionExtent.Y);
		Json->SetNumberField(TEXT("collisionExtentZ"), CollisionExtent.Z);
		float OverlapSpacing = 0.0f;
		if (const FFloatProperty* const SpacingProperty = FindFProperty<FFloatProperty>(Segment->GetClass(), TEXT("mPathOverlapVehicleSpacing")))
		{
			OverlapSpacing = SpacingProperty->GetPropertyValue_InContainer(Segment);
		}
		Json->SetNumberField(TEXT("overlapVehicleSpacingCm"), OverlapSpacing);
		const USplineComponent* const Spline = Segment->GetSplineComponent();
		const float Length = Spline == nullptr ? 0.0f : Spline->GetSplineLength();
		Json->SetNumberField(TEXT("lengthCm"), Length);
		TArray<TSharedPtr<FJsonValue>> Samples;
		if (Spline != nullptr && FMath::IsFinite(Length) && Length > 0.0f)
		{
			const int32 Requested = FMath::Clamp(FMath::CeilToInt(Length / SampleSpacingCm) + 1, 2, 257);
			const int32 Allowed = FMath::Min(Requested, MaximumSamples - InOutSampleCount);
			for (int32 Index = 0; Index < Allowed; ++Index)
			{
				const float Distance = Allowed == 1 ? 0.0f : Length * static_cast<float>(Index) / static_cast<float>(Allowed - 1);
				const FVector Location = Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
				TSharedRef<FJsonObject> Point = MakeShared<FJsonObject>();
				Point->SetNumberField(TEXT("distanceCm"), Distance);
				Point->SetNumberField(TEXT("x"), Location.X);
				Point->SetNumberField(TEXT("y"), Location.Y);
				Point->SetNumberField(TEXT("z"), Location.Z);
				Samples.Add(MakeShared<FJsonValueObject>(Point));
			}
			InOutSampleCount += Allowed;
		}
		Json->SetArrayField(TEXT("sampledWorldPoints"), Samples);
	}

	FString StatusCode(const FPathFinderRouteMaintenanceResult& Result)
	{
		return FString::Printf(TEXT("outcome=%d,status=%d"), static_cast<int32>(Result.Outcome), static_cast<int32>(Result.Status));
	}

	void WriteMinimizeFixture(const TCHAR* ValidationPhase, const FPathFinderRouteMaintenanceResult& Result, const AFGVehiclePathSegment* Segment)
	{
		if (Segment == nullptr || Result.bSucceeded)
		{
			return;
		}
		const FString Phase = Result.DiagnosticPhase.IsEmpty() ? ValidationPhase : Result.DiagnosticPhase;
		if (Phase != TEXT("minimize.geometry-contact") && Phase != TEXT("minimize.plan-partition"))
		{
			return;
		}
		TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetNumberField(TEXT("schemaVersion"), 1);
		Root->SetStringField(TEXT("mode"), TEXT("minimize"));
		Root->SetStringField(TEXT("phase"), Phase);
		Root->SetStringField(TEXT("resultCode"), StatusCode(Result));
		Root->SetStringField(TEXT("reason"), Result.FailureReason.Left(1024));
		Root->SetStringField(TEXT("geometryModel"), TEXT("continuousGreenCenterVsCounterpartSweptObbSat"));
		Root->SetNumberField(TEXT("sampleSpacingCm"), SampleSpacingCm);
		float MinimumLength = 0.0f;
		float MaximumLength = 0.0f;
		const bool bHasCdoLimits = ReadLengthLimits(Segment, MinimumLength, MaximumLength);
		Root->SetBoolField(TEXT("hasCdoLimits"), bHasCdoLimits);
		Root->SetNumberField(TEXT("minimumLengthCm"), MinimumLength);
		Root->SetNumberField(TEXT("maximumLengthCm"), MaximumLength);
		if (Phase == TEXT("minimize.geometry-contact"))
		{
			Root->SetNumberField(TEXT("calculatedIntervalStartCm"), 0.0f);
			Root->SetNumberField(TEXT("calculatedIntervalEndCm"), 0.0f);
			Root->SetField(TEXT("plannedStartTrimCm"), MakeShared<FJsonValueNull>());
			Root->SetField(TEXT("plannedEndTrimCm"), MakeShared<FJsonValueNull>());
			Root->SetBoolField(TEXT("expectedGeometryContact"), false);
		}
		else
		{
			Root->SetNumberField(TEXT("calculatedIntervalStartCm"), Result.DiagnosticOverlapStart);
			Root->SetNumberField(TEXT("calculatedIntervalEndCm"), Result.DiagnosticOverlapEnd);
			Root->SetNumberField(TEXT("plannedStartTrimCm"), 0.0f);
			Root->SetNumberField(TEXT("plannedEndTrimCm"), 0.0f);
			Root->SetBoolField(TEXT("expectedGeometryContact"), true);
			Root->SetBoolField(TEXT("expectedPlannerAcceptance"), false);
		}
		int32 SampleCount = 0;
		TSharedRef<FJsonObject> Green = MakeShared<FJsonObject>();
		AddSegmentSnapshot(Segment, Green, SampleCount);
		Root->SetObjectField(TEXT("green"), Green);
		Root->SetNumberField(TEXT("greenLengthCm"), Result.DiagnosticPhase.IsEmpty() ? Green->GetNumberField(TEXT("lengthCm")) : Result.DiagnosticGreenLength);
		Root->SetNumberField(TEXT("overlapStartCm"), Result.DiagnosticOverlapStart);
		Root->SetNumberField(TEXT("overlapEndCm"), Result.DiagnosticOverlapEnd);
		Root->SetNumberField(TEXT("startCapacityCm"), Result.DiagnosticStartCapacity);
		Root->SetNumberField(TEXT("endCapacityCm"), Result.DiagnosticEndCapacity);
		TSet<const AFGVehiclePathSegment*> Counterparts;
		bool bCounterpartsTruncated = false;
		for (const FVehiclePathBlock& Block : Segment->GetVehiclePathBlocks())
		{
			for (const FVehiclePathBlockReference& Reference : Block.OverlappingBlocks)
			{
				if (Reference.Segment == nullptr || Reference.Segment == Segment || Counterparts.Contains(Reference.Segment))
				{
					continue;
				}
				if (Counterparts.Num() >= MaximumCounterparts)
				{
					bCounterpartsTruncated = true;
					continue;
				}
				Counterparts.Add(Reference.Segment);
			}
		}
		TArray<TSharedPtr<FJsonValue>> CounterpartJson;
		for (const AFGVehiclePathSegment* Counterpart : Counterparts)
		{
			TSharedRef<FJsonObject> CounterpartObject = MakeShared<FJsonObject>();
			AddSegmentSnapshot(Counterpart, CounterpartObject, SampleCount);
			CounterpartJson.Add(MakeShared<FJsonValueObject>(CounterpartObject));
		}
		Root->SetArrayField(TEXT("counterparts"), CounterpartJson);
		Root->SetBoolField(TEXT("counterpartsTruncated"), bCounterpartsTruncated);
		Root->SetNumberField(TEXT("sampleCount"), SampleCount);
		FString Json;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
		if (FJsonSerializer::Serialize(Root, Writer))
		{
			const FString FixturePath = GetFixturePath();
			FString StoreFailureReason;
			FPathFinderRouteMaintenanceDiagnostics::TryStoreReplayableFixture(Json, FixturePath, StoreFailureReason);
		}
	}
}

namespace PathFinder::RouteMaintenanceDiagnostics::HoverCapture
{
	FString HoverCaptureId;
	uint64 HoverSequence = 0;
	uint64 HoverGeneration = 0;
}

void FPathFinderRouteMaintenanceDiagnostics::BeginHoverCapture()
{
	PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverCaptureId = FGuid::NewGuid().ToString();
	PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverSequence = 0;
	++PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverGeneration;
}

uint64 FPathFinderRouteMaintenanceDiagnostics::GetHoverCaptureGeneration()
{
	return PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverGeneration;
}

FString FPathFinderRouteMaintenanceDiagnostics::GetHoverLogPath()
{
	return FPaths::ConvertRelativePathToFull(PathFinder::RouteMaintenanceDiagnostics::GetLogPath());
}

void FPathFinderRouteMaintenanceDiagnostics::RecordClickLine(const FString& Line)
{
	if (PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverCaptureId.IsEmpty())
	{
		BeginHoverCapture();
	}
	PathFinder::RouteMaintenanceDiagnostics::AppendLogLine(FString::Printf(
		TEXT("mod=PathFinder capture=%s seq=%llu utc=%s monotonic=%.3f schema=route-hover-1 build=%s %s"),
		*PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverCaptureId,
		++PathFinder::RouteMaintenanceDiagnostics::HoverCapture::HoverSequence,
		*FDateTime::UtcNow().ToIso8601(), FPlatformTime::Seconds(), ANSI_TO_TCHAR(__DATE__ " " __TIME__), *Line));
}

void FPathFinderRouteMaintenanceDiagnostics::RecordActionStart(const TCHAR* const Mode, const FString& ActionId)
{
	using namespace PathFinder::RouteMaintenanceDiagnostics;
	AppendLogLine(FString::Printf(TEXT("actionId=\"%s\" mode=\"%s\" phase=\"server.request.started\""), *ActionId, Mode));
}

FPathFinderRouteMaintenanceActionSnapshot FPathFinderRouteMaintenanceDiagnostics::CaptureActionSnapshot(
	const AFGVehiclePathSegment* const Segment,
	const AFGVehiclePathNode* const Node,
	const float RequestDistanceAlongSpline)
{
	using namespace PathFinder::RouteMaintenanceDiagnostics;
	FPathFinderRouteMaintenanceActionSnapshot Snapshot;
	Snapshot.RequestDistanceAlongSpline = RequestDistanceAlongSpline;
	Snapshot.SegmentId = GetSegmentId(Segment);
	Snapshot.NodeId = GetNodeId(Node);
	if (Segment != nullptr)
	{
		Snapshot.StartNodeId = GetNodeId(Segment->GetStartNode());
		Snapshot.EndNodeId = GetNodeId(Segment->GetEndNode());
		Snapshot.bSegmentWasJunction = Segment->IsJunctionBlock();
		ReadLengthLimits(Segment, Snapshot.MinimumLength, Snapshot.MaximumLength);
		if (const USplineComponent* const Spline = Segment->GetSplineComponent())
		{
			Snapshot.SegmentLength = Spline->GetSplineLength();
		}
	}
	if (Node != nullptr)
	{
		const TArray<AFGVehiclePathSegment*>& Arriving = Node->GetArrivingConnections();
		const TArray<AFGVehiclePathSegment*>& Leaving = Node->GetLeavingConnections();
		Snapshot.ArrivingSegmentId = Arriving.Num() == 1 ? GetSegmentId(Arriving[0]) : FString::Printf(TEXT("count-%d"), Arriving.Num());
		Snapshot.LeavingSegmentId = Leaving.Num() == 1 ? GetSegmentId(Leaving[0]) : FString::Printf(TEXT("count-%d"), Leaving.Num());
	}
	return Snapshot;
}

FString FPathFinderRouteMaintenanceDiagnostics::FormatActionSnapshot(const FPathFinderRouteMaintenanceActionSnapshot& Snapshot)
{
	return FString::Printf(
		TEXT("snapshotSegment=%s snapshotLengthCm=%.3f snapshotMinCm=%.3f snapshotMaxCm=%.3f snapshotRequestDistanceCm=%.3f snapshotJunction=%d snapshotStartNode=%s snapshotEndNode=%s snapshotNode=%s snapshotArriving=%s snapshotLeaving=%s"),
		*Snapshot.SegmentId, Snapshot.SegmentLength, Snapshot.MinimumLength, Snapshot.MaximumLength,
		Snapshot.RequestDistanceAlongSpline, Snapshot.bSegmentWasJunction ? 1 : 0,
		*Snapshot.StartNodeId, *Snapshot.EndNodeId, *Snapshot.NodeId, *Snapshot.ArrivingSegmentId, *Snapshot.LeavingSegmentId);
}

void FPathFinderRouteMaintenanceDiagnostics::RecordActionResult(
	const TCHAR* const Mode,
	const FString& ActionId,
	const TCHAR* const ValidationPhase,
	const FPathFinderRouteMaintenanceResult& Result,
	const FPathFinderRouteMaintenanceActionSnapshot& Snapshot)
{
	using namespace PathFinder::RouteMaintenanceDiagnostics;
	const float MinimumLength = Snapshot.MinimumLength;
	const float MaximumLength = Snapshot.MaximumLength;
	const float RequestDistanceAlongSpline = Snapshot.RequestDistanceAlongSpline;
	const TCHAR* const ResolvedPhase = Result.DiagnosticPhase.IsEmpty() ? ValidationPhase : *Result.DiagnosticPhase;
	const float Length = Snapshot.SegmentLength;
	const FString RequestDistance = RequestDistanceAlongSpline == -1.0f
		? TEXT("not-applicable")
		: (FMath::IsFinite(RequestDistanceAlongSpline) && RequestDistanceAlongSpline >= 0.0f
			? FString::Printf(TEXT("%.3f"), RequestDistanceAlongSpline)
			: TEXT("nonfinite"));
	AppendLogLine(FString::Printf(
		TEXT("actionId=\"%s\" mode=\"%s\" result=\"%s\" success=%d phase=\"%s\" predicate=\"%s\" detail=\"%s\" reason=\"%s\" segment=\"%s\" lengthCm=%.3f minCm=%.3f maxCm=%.3f requestDistanceAlongSplineCm=\"%s\" junction=%d startNode=\"%s\" endNode=\"%s\" node=\"%s\" arriving=\"%s\" leaving=\"%s\" greenLengthCm=%.3f overlapStartCm=%.3f overlapEndCm=%.3f startCapacityCm=%.3f endCapacityCm=%.3f createdNode=\"%s\" replacementSegment=\"%s\" cleanup=\"%s\""),
		*ActionId, Mode, *StatusCode(Result), Result.bSucceeded ? 1 : 0, ResolvedPhase,
		*EscapeLogValue(Result.DiagnosticPhase.IsEmpty() ? Result.FailureReason : Result.DiagnosticPhase),
		*EscapeLogValue(Result.DiagnosticDetails, 2048), *EscapeLogValue(Result.FailureReason), *Snapshot.SegmentId, Length, MinimumLength, MaximumLength,
		*RequestDistance,
		Snapshot.bSegmentWasJunction ? 1 : 0,
		*Snapshot.StartNodeId, *Snapshot.EndNodeId, *Snapshot.NodeId, *Snapshot.ArrivingSegmentId, *Snapshot.LeavingSegmentId,
		Result.DiagnosticGreenLength, Result.DiagnosticOverlapStart, Result.DiagnosticOverlapEnd,
		Result.DiagnosticStartCapacity, Result.DiagnosticEndCapacity, *GetNodeId(Result.CreatedNode),
		*GetSegmentId(Result.ReplacementSegment), Result.Outcome == EPathFinderRouteMaintenanceOutcome::NativePartialFailure ? TEXT("manual-repair-required") : TEXT("not-required")));
}

bool FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixture(
	const FString& Json, FPathFinderMinimizeDiagnosticFixture& OutFixture, FString& OutFailureReason)
{
	OutFixture = FPathFinderMinimizeDiagnosticFixture();
	OutFailureReason.Reset();
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutFailureReason = TEXT("Fixture JSON is invalid.");
		return false;
	}
	double SchemaVersion = 0.0;
	FString Mode;
	if (!Root->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion)
		|| SchemaVersion != 1.0
		|| !Root->TryGetStringField(TEXT("mode"), Mode)
		|| Mode != TEXT("minimize"))
	{
		OutFailureReason = TEXT("Fixture schema is not a supported minimize capture.");
		return false;
	}
	if (!PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("greenLengthCm"), OutFixture.GreenLength, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("overlapStartCm"), OutFixture.OverlapStart, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("overlapEndCm"), OutFixture.OverlapEnd, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("startCapacityCm"), OutFixture.StartCapacity, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("endCapacityCm"), OutFixture.EndCapacity, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("minimumLengthCm"), OutFixture.MinimumLength, OutFailureReason)
		|| !PathFinder::RouteMaintenanceDiagnostics::ReadFiniteNumber(Root, TEXT("maximumLengthCm"), OutFixture.MaximumLength, OutFailureReason)
		|| !Root->TryGetBoolField(TEXT("hasCdoLimits"), OutFixture.bHasCdoLimits)
		|| !OutFixture.bHasCdoLimits)
	{
		if (OutFailureReason.IsEmpty())
		{
			OutFailureReason = TEXT("Fixture does not contain verified CDO length limits.");
		}
		return false;
	}
	if (OutFixture.GreenLength <= 0.0f || OutFixture.MinimumLength < 0.0f
		|| OutFixture.MaximumLength <= OutFixture.MinimumLength || OutFixture.OverlapStart < 0.0f
		|| OutFixture.OverlapEnd < OutFixture.OverlapStart || OutFixture.OverlapEnd > OutFixture.GreenLength
		|| OutFixture.StartCapacity < 0.0f || OutFixture.EndCapacity < 0.0f)
	{
		OutFailureReason = TEXT("Fixture planner inputs are outside their valid bounds.");
		return false;
	}
	const TSharedPtr<FJsonObject>* GreenJson = nullptr;
	if (!Root->TryGetObjectField(TEXT("green"), GreenJson) || GreenJson == nullptr)
	{
		OutFailureReason = TEXT("Fixture is missing sampled green geometry.");
		return false;
	}
	int32 SampleCount = 0;
	if (!PathFinder::RouteMaintenanceDiagnostics::TryLoadSegmentGeometry(*GreenJson, OutFixture.Green, SampleCount, OutFailureReason)
		|| !FMath::IsNearlyEqual(OutFixture.GreenLength, OutFixture.Green.Length, KINDA_SMALL_NUMBER))
	{
		if (OutFailureReason.IsEmpty())
		{
			OutFailureReason = TEXT("Fixture green length does not match its sampled geometry.");
		}
		return false;
	}
	const TArray<TSharedPtr<FJsonValue>>* CounterpartJson = nullptr;
	if (!Root->TryGetArrayField(TEXT("counterparts"), CounterpartJson) || CounterpartJson == nullptr
		|| CounterpartJson->Num() > PathFinder::RouteMaintenanceDiagnostics::MaximumCounterparts)
	{
		OutFailureReason = TEXT("Fixture counterpart list is missing or exceeds the replay work budget.");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& CounterpartValue : *CounterpartJson)
	{
		const TSharedPtr<FJsonObject> Counterpart = CounterpartValue.IsValid() ? CounterpartValue->AsObject() : nullptr;
		FPathFinderMinimizeDiagnosticFixture::FSegmentGeometry& OutCounterpart = OutFixture.Counterparts.AddDefaulted_GetRef();
		if (!PathFinder::RouteMaintenanceDiagnostics::TryLoadSegmentGeometry(Counterpart, OutCounterpart, SampleCount, OutFailureReason))
		{
			return false;
		}
	}
	bool bTruncated = false;
	if (!Root->TryGetBoolField(TEXT("counterpartsTruncated"), bTruncated) || bTruncated)
	{
		OutFailureReason = TEXT("Fixture counterpart capture is missing or truncated and cannot reproduce geometry.");
		return false;
	}
	double DeclaredSampleCount = 0.0;
	if (!Root->TryGetNumberField(TEXT("sampleCount"), DeclaredSampleCount) || DeclaredSampleCount != SampleCount)
	{
		OutFailureReason = TEXT("Fixture declared sample count does not match its geometry.");
		return false;
	}
	Root->TryGetBoolField(TEXT("expectedGeometryContact"), OutFixture.bExpectedGeometryContact);
	OutFixture.bHasExpectedGeometryContact = Root->HasField(TEXT("expectedGeometryContact"));
	Root->TryGetBoolField(TEXT("expectedPlannerAcceptance"), OutFixture.bExpectedPlannerAcceptance);
	OutFixture.bHasExpectedPlannerAcceptance = Root->HasField(TEXT("expectedPlannerAcceptance"));
	return true;
}

bool FPathFinderRouteMaintenanceDiagnostics::TryLoadMinimizeFixtureFile(
	const FString& AbsolutePath, FPathFinderMinimizeDiagnosticFixture& OutFixture, FString& OutFailureReason)
{
	OutFailureReason.Reset();
	if (AbsolutePath.IsEmpty() || FPaths::IsRelative(AbsolutePath))
	{
		OutFailureReason = TEXT("Replay fixture path must be an absolute path.");
		return false;
	}
	const int64 FileSize = IFileManager::Get().FileSize(*AbsolutePath);
	if (FileSize < 0 || FileSize > PathFinder::RouteMaintenanceDiagnostics::MaximumFixtureBytes)
	{
		OutFailureReason = TEXT("Replay fixture is missing or exceeds the 2 MiB safety limit.");
		return false;
	}
	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *AbsolutePath))
	{
		OutFailureReason = TEXT("Replay fixture could not be read.");
		return false;
	}
	return TryLoadMinimizeFixture(Json, OutFixture, OutFailureReason);
}

bool FPathFinderRouteMaintenanceDiagnostics::TryStoreReplayableFixture(
	const FString& Json, const FString& AbsolutePath, FString& OutFailureReason)
{
	OutFailureReason.Reset();
	if (AbsolutePath.IsEmpty() || FPaths::IsRelative(AbsolutePath))
	{
		OutFailureReason = TEXT("Replay fixture path must be an absolute path.");
		return false;
	}
	if (Json.Len() > PathFinder::RouteMaintenanceDiagnostics::MaximumFixtureBytes)
	{
		OutFailureReason = TEXT("Replay fixture exceeds the 2 MiB safety limit.");
		return false;
	}
	FTCHARToUTF8 Utf8Json(*Json);
	if (Utf8Json.Length() > PathFinder::RouteMaintenanceDiagnostics::MaximumFixtureBytes)
	{
		OutFailureReason = TEXT("Replay fixture exceeds the 2 MiB safety limit.");
		return false;
	}
	FPathFinderMinimizeDiagnosticFixture Fixture;
	if (!TryLoadMinimizeFixture(Json, Fixture, OutFailureReason))
	{
		return false;
	}
	const FString Directory = FPaths::GetPath(AbsolutePath);
	if (!IFileManager::Get().MakeDirectory(*Directory, true))
	{
		OutFailureReason = TEXT("Replay fixture directory could not be created.");
		return false;
	}
	const FString TemporaryPath = FString::Printf(
		TEXT("%s.%s.tmp"), *AbsolutePath, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (!FFileHelper::SaveStringToFile(Json, *TemporaryPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutFailureReason = TEXT("Replay fixture temporary file could not be written.");
		return false;
	}
	FPathFinderMinimizeDiagnosticFixture TemporaryFixture;
	FString TemporaryFailureReason;
	const bool bTemporaryFixtureValid = TryLoadMinimizeFixtureFile(TemporaryPath, TemporaryFixture, TemporaryFailureReason);
	if (!bTemporaryFixtureValid)
	{
		IFileManager::Get().Delete(*TemporaryPath, false, true, true);
		OutFailureReason = FString::Printf(TEXT("Replay fixture temporary file did not validate: %s"), *TemporaryFailureReason);
		return false;
	}
	if (!IFileManager::Get().Move(*AbsolutePath, *TemporaryPath, true, true, true, true))
	{
		IFileManager::Get().Delete(*TemporaryPath, false, true, true);
		OutFailureReason = TEXT("Replay fixture temporary file could not replace the previous capture.");
		return false;
	}
	return true;
}

bool FPathFinderRouteMaintenanceDiagnostics::ReplayMinimizeFixture(
	const FPathFinderMinimizeDiagnosticFixture& Fixture, FPathFinderMinimizeDiagnosticReplay& OutReplay)
{
	OutReplay = FPathFinderMinimizeDiagnosticReplay();
	TArray<TArray<FPathFinderMinimizeSplineSample>> CounterpartSamples;
	TArray<FVector> CounterpartExtents;
	TArray<float> CounterpartSpacings;
	CounterpartSamples.Reserve(Fixture.Counterparts.Num());
	CounterpartExtents.Reserve(Fixture.Counterparts.Num());
	CounterpartSpacings.Reserve(Fixture.Counterparts.Num());
	for (const FPathFinderMinimizeDiagnosticFixture::FSegmentGeometry& Counterpart : Fixture.Counterparts)
	{
		CounterpartSamples.Add(Counterpart.Samples);
		CounterpartExtents.Add(Counterpart.VehicleExtents);
		CounterpartSpacings.Add(Counterpart.OverlapVehicleSpacing);
	}
	OutReplay.bGeometryContact = FPathFinderRouteMaintenance::FindMinimizeGeometryContactIntervals(
		Fixture.Green.Samples,
		CounterpartSamples,
		Fixture.Green.VehicleExtents,
		CounterpartExtents,
		Fixture.Green.OverlapVehicleSpacing,
		CounterpartSpacings,
		OutReplay.ContactIntervals);
	if (!OutReplay.bGeometryContact)
	{
		OutReplay.FailureReason = TEXT("Current geometry replay found no contact interval.");
		return true;
	}
	OutReplay.OverlapStart = OutReplay.ContactIntervals[0].StartDistance;
	OutReplay.OverlapEnd = OutReplay.ContactIntervals.Last().EndDistance;
	// A replay only analyzes the captured source curve and contact spans; it never mutates route geometry.
	OutReplay.bPlannerAccepted = FPathFinderRouteMaintenance::PlanMinimizePartitionCuts(
		Fixture.GreenLength,
		OutReplay.ContactIntervals,
		FPathFinderRouteLengthLimits{Fixture.MinimumLength, Fixture.MaximumLength},
		OutReplay.PlannedCutOffsets);
	if (!OutReplay.bPlannerAccepted)
	{
		OutReplay.FailureReason = TEXT("Current geometry-preserving partition planner rejected the calculated contact interval; replay did not mutate route geometry.");
	}
	return true;
}

FString FPathFinderRouteMaintenanceDiagnostics::BuildBuiltinMinimizeFixtureJson()
{
	return TEXT("{\"schemaVersion\":1,\"mode\":\"minimize\",\"hasCdoLimits\":true,\"greenLengthCm\":1000,\"overlapStartCm\":0,\"overlapEndCm\":0,\"startCapacityCm\":250,\"endCapacityCm\":250,\"minimumLengthCm\":100,\"maximumLengthCm\":2000,\"sampleCount\":17,\"counterpartsTruncated\":false,\"expectedGeometryContact\":true,\"expectedPlannerAcceptance\":true,\"green\":{\"collisionExtentX\":50,\"collisionExtentY\":50,\"collisionExtentZ\":50,\"overlapVehicleSpacingCm\":0,\"lengthCm\":1000,\"sampledWorldPoints\":[{\"distanceCm\":0,\"x\":0,\"y\":0,\"z\":0},{\"distanceCm\":100,\"x\":100,\"y\":0,\"z\":0},{\"distanceCm\":200,\"x\":200,\"y\":0,\"z\":0},{\"distanceCm\":300,\"x\":300,\"y\":0,\"z\":0},{\"distanceCm\":400,\"x\":400,\"y\":0,\"z\":0},{\"distanceCm\":500,\"x\":500,\"y\":0,\"z\":0},{\"distanceCm\":600,\"x\":600,\"y\":0,\"z\":0},{\"distanceCm\":700,\"x\":700,\"y\":0,\"z\":0},{\"distanceCm\":800,\"x\":800,\"y\":0,\"z\":0},{\"distanceCm\":900,\"x\":900,\"y\":0,\"z\":0},{\"distanceCm\":1000,\"x\":1000,\"y\":0,\"z\":0}]},\"counterparts\":[{\"collisionExtentX\":50,\"collisionExtentY\":50,\"collisionExtentZ\":50,\"overlapVehicleSpacingCm\":0,\"lengthCm\":500,\"sampledWorldPoints\":[{\"distanceCm\":0,\"x\":500,\"y\":-250,\"z\":0},{\"distanceCm\":100,\"x\":500,\"y\":-150,\"z\":0},{\"distanceCm\":200,\"x\":500,\"y\":-50,\"z\":0},{\"distanceCm\":300,\"x\":500,\"y\":50,\"z\":0},{\"distanceCm\":400,\"x\":500,\"y\":150,\"z\":0},{\"distanceCm\":500,\"x\":500,\"y\":250,\"z\":0}]}]}");
}
