#pragma once

#include "Components/SplineComponent.h"
#include "CoreMinimal.h"

namespace PathFinder::RouteMaintenance
{
	/** Aligns a straight, same-grade seam's endpoint tangents in world space. */
	bool StraightenMendTangents(
		TArray<FSplinePointData>& Incoming,
		const FTransform& IncomingTransform,
		TArray<FSplinePointData>& Outgoing,
		const FTransform& OutgoingTransform,
		bool* bOutGradeMismatch = nullptr);
}
