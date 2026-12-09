#include "PathFinderRouteMapRenderer.h"

using namespace PathFinder::RouteMap;
using namespace PathFinder::Routing;

#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/CanvasRenderTarget2D.h"
#include "Engine/Texture2D.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "PathFinderRouteMapProjection.h"
#include "PathFinderRouteMapSnapshot.h"
#include "UObject/StrongObjectPtr.h"

namespace PathFinder::RouteMap::Renderer
{
	constexpr float RouteLineThickness = 4.0f;
	constexpr float RouteDirectionMarkerSize = 11.0f;
	const FLinearColor PathFinderRouteLineFicsitOrange = FLinearColor::FromSRGBColor(FColor(242, 101, 17, 235));
	const FLinearColor PathFinderRouteLineUnusedGrey = FLinearColor::FromSRGBColor(FColor(105, 105, 105, 220));
	const TCHAR* RouteDirectionMarkerTexturePath = TEXT("/PathFinder2/RouteMap/T_PathFinderRouteDirection.T_PathFinderRouteDirection");

	UTexture2D* GetRouteDirectionMarkerTexture()
	{
		static TStrongObjectPtr<UTexture2D> DirectionMarkerTexture;
		if (!DirectionMarkerTexture.IsValid())
		{
			DirectionMarkerTexture.Reset(LoadObject<UTexture2D>(nullptr, RouteDirectionMarkerTexturePath));
		}
		return DirectionMarkerTexture.Get();
	}

	void DrawRouteDirectionMarker(UCanvas* Canvas, const FVector2D& MarkerCenter, const FVector2D& CardinalDirection)
	{
		UTexture2D* DirectionMarkerTexture = GetRouteDirectionMarkerTexture();
		if (Canvas == nullptr || DirectionMarkerTexture == nullptr)
		{
			return;
		}

		const float RotationDegrees = FMath::RadiansToDegrees(FMath::Atan2(CardinalDirection.Y, CardinalDirection.X));
		const FVector2D MarkerDimensions(RouteDirectionMarkerSize, RouteDirectionMarkerSize);
		Canvas->K2_DrawTexture(
			DirectionMarkerTexture,
			MarkerCenter - MarkerDimensions * 0.5f,
			MarkerDimensions,
			FVector2D::ZeroVector,
			FVector2D::UnitVector,
			FLinearColor::White,
			BLEND_Translucent,
			RotationDegrees,
			FVector2D(0.5f, 0.5f));
	}

	void DrawRoutePolyline(UCanvas* Canvas, const TArray<FVector>& WorldPoints, const FLinearColor& Color, const bool bDrawArrow)
	{
		if (Canvas == nullptr || WorldPoints.Num() < 2)
		{
			return;
		}

		float TotalLength = 0.0f;
		for (int32 PointIndex = 1; PointIndex < WorldPoints.Num(); ++PointIndex)
		{
			const FVector2D StartPoint = FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoints[PointIndex - 1]);
			const FVector2D EndPoint = FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoints[PointIndex]);
			Canvas->K2_DrawLine(StartPoint, EndPoint, RouteLineThickness, Color);
			TotalLength += FVector2D::Distance(StartPoint, EndPoint);
		}

		if (!bDrawArrow || TotalLength <= RouteDirectionMarkerSize)
		{
			return;
		}

		const float ArrowDistance = TotalLength * 0.5f;
		float TraversedLength = 0.0f;
		for (int32 PointIndex = 1; PointIndex < WorldPoints.Num(); ++PointIndex)
		{
			const FVector2D StartPoint = FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoints[PointIndex - 1]);
			const FVector2D EndPoint = FPathFinderRouteMapProjection::ProjectWorldPoint(WorldPoints[PointIndex]);
			const float SegmentLength = FVector2D::Distance(StartPoint, EndPoint);
			if (TraversedLength + SegmentLength < ArrowDistance || SegmentLength <= UE_SMALL_NUMBER)
			{
				TraversedLength += SegmentLength;
				continue;
			}

			const FVector2D Direction = (EndPoint - StartPoint) / SegmentLength;
			const float SegmentAlpha = (ArrowDistance - TraversedLength) / SegmentLength;
			const FVector2D MarkerCenter = FMath::Lerp(StartPoint, EndPoint, SegmentAlpha);
			const FVector2D CardinalDirection = FMath::Abs(Direction.X) >= FMath::Abs(Direction.Y)
				? FVector2D(FMath::Sign(Direction.X), 0.0f)
				: FVector2D(0.0f, FMath::Sign(Direction.Y));
			DrawRouteDirectionMarker(Canvas, MarkerCenter, CardinalDirection);
			return;
		}
	}

	void DrawRouteSegment(
		UCanvas* Canvas,
		const FString& SegmentKey,
		const FPathFinderRouteMapSnapshot& RouteSnapshot,
		const TSet<FString>& AssignedSegmentKeys,
		const TMultiMap<FString, FPathFinderPaintSample>& AssignedSamplesBySegmentKey)
	{
		const TArray<FVector>* WorldPoints = RouteSnapshot.GetWorldPointsBySegmentKey().Find(SegmentKey);
		if (Canvas == nullptr || WorldPoints == nullptr)
		{
			return;
		}

		const bool bAssigned = AssignedSegmentKeys.Contains(SegmentKey);
		const FLinearColor SegmentColor = bAssigned ? PathFinderRouteLineFicsitOrange : PathFinderRouteLineUnusedGrey;
		DrawRoutePolyline(Canvas, *WorldPoints, SegmentColor, !bAssigned);

		if (!bAssigned)
		{
			return;
		}

		TArray<FPathFinderPaintSample> AssignedSamples;
		AssignedSamplesBySegmentKey.MultiFind(SegmentKey, AssignedSamples);
		for (const FPathFinderPaintSample& AssignedSample : AssignedSamples)
		{
			DrawRoutePolyline(Canvas, AssignedSample.WorldPoints, SegmentColor, true);
		}
	}

	void DrawTileClear(UCanvas* Canvas, const FIntRect& TileRect, const FLinearColor& ClearColor)
	{
		Canvas->Canvas->SetRenderTargetScissorRect(TileRect);
		FCanvasTileItem ClearTile(
			FVector2D(static_cast<double>(TileRect.Min.X), static_cast<double>(TileRect.Min.Y)),
			FVector2D(static_cast<double>(TileRect.Width()), static_cast<double>(TileRect.Height())),
			ClearColor);
		ClearTile.BlendMode = SE_BLEND_Opaque;
		Canvas->Canvas->DrawItem(ClearTile);
	}
}

using namespace PathFinder::RouteMap::Renderer;

bool FPathFinderRouteMapRenderer::ClearTile(
	UObject* WorldContextObject,
	UCanvasRenderTarget2D* RenderTarget,
	const FIntRect& TileRect,
	const FLinearColor& ClearColor)
{
	if (WorldContextObject == nullptr || RenderTarget == nullptr)
	{
		return false;
	}

	UCanvas* Canvas = nullptr;
	FVector2D RenderTargetSize;
	FDrawToRenderTargetContext DrawContext;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(WorldContextObject, RenderTarget, Canvas, RenderTargetSize, DrawContext);
	if (Canvas == nullptr || Canvas->Canvas == nullptr)
	{
		UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(WorldContextObject, DrawContext);
		return false;
	}

	DrawTileClear(Canvas, TileRect, ClearColor);
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(WorldContextObject, DrawContext);
	return true;
}

bool FPathFinderRouteMapRenderer::DrawSegment(
	UObject* WorldContextObject,
	UCanvasRenderTarget2D* RenderTarget,
	const FIntRect& TileRect,
	const FString& SegmentKey,
	const FPathFinderRouteMapSnapshot& RouteSnapshot,
	const TSet<FString>& AssignedSegmentKeys,
	const TMultiMap<FString, FPathFinderPaintSample>& AssignedSamplesBySegmentKey)
{
	if (WorldContextObject == nullptr || RenderTarget == nullptr)
	{
		return false;
	}

	UCanvas* Canvas = nullptr;
	FVector2D RenderTargetSize;
	FDrawToRenderTargetContext DrawContext;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(WorldContextObject, RenderTarget, Canvas, RenderTargetSize, DrawContext);
	if (Canvas == nullptr || Canvas->Canvas == nullptr)
	{
		UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(WorldContextObject, DrawContext);
		return false;
	}

	Canvas->Canvas->SetRenderTargetScissorRect(TileRect);
	DrawRouteSegment(
		Canvas,
		SegmentKey,
		RouteSnapshot,
		AssignedSegmentKeys,
		AssignedSamplesBySegmentKey);

	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(WorldContextObject, DrawContext);
	return true;
}
