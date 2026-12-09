#include "PathFinderPipeXRayOverlay.h"

#include "PathFinderPipeXRayData.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "UObject/UnrealType.h"

#include <array>

namespace PathFinder::PipeXRay
{
	constexpr std::array<EState, 16> IconDisplayPriority = {
		EState::ValveClosed, EState::WrongDirection, EState::OpenEnd, EState::Stalled,
		EState::Sloshing, EState::Trickle, EState::Draining, EState::PersistentFillDrop,
		EState::HighPumpHead, EState::PumpNoHead, EState::ConsumerIdle, EState::Filling,
		EState::ThroughFlow, EState::BranchDraw, EState::AtFlowLimit, EState::Overfilled
	};
	constexpr size_t RedPriorityThrough = 6;
	constexpr size_t YellowPriorityThrough = 11;
	static_assert([] {
		uint32 Mask = 0;
		for (const EState State : IconDisplayPriority)
		{
			const uint32 StateMask = 1u << static_cast<uint8>(State);
			if (Mask & StateMask) return false;
			Mask |= StateMask;
		}
		return Mask == 0xFFFFu;
	}(), "Icon display priority must contain every distinct EState bit exactly once");

	namespace OverlayDetail
	{
		constexpr float IconSize = 24.0f;
		const FLinearColor Rim(0.015f, 0.025f, 0.035f, 0.95f);
		const FLinearColor Empty(0.26f, 0.32f, 0.36f, 0.95f);
		const FLinearColor Fluid(0.05f, 0.75f, 1.0f, 1.0f);
		const FLinearColor PriorityRed = FLinearColor::FromSRGBColor(FColor(255, 75, 65));
		const FLinearColor PriorityYellow = FLinearColor::FromSRGBColor(FColor(255, 208, 74));
		const FLinearColor PriorityGreen = FLinearColor::FromSRGBColor(FColor(98, 216, 139));

		// Clip before projection so a segment crossing the camera cannot span the screen.
		bool ClipNear(FVector& A, FVector& B, const FVector& Eye, const FVector& Forward, double NearDistance)
		{
			const double DA = FVector::DotProduct(A - Eye, Forward);
			const double DB = FVector::DotProduct(B - Eye, Forward);
			if (DA < NearDistance && DB < NearDistance) return false;
			if (DA < NearDistance) A = FMath::Lerp(A, B, (NearDistance - DA) / (DB - DA));
			else if (DB < NearDistance) B = FMath::Lerp(B, A, (NearDistance - DB) / (DA - DB));
			return true;
		}

		bool ClipScreen(FVector2D& A, FVector2D& B, const FVector2D& Size)
		{
			const FVector2D Delta = B - A;
			double First = 0.0, Last = 1.0;
			auto Clip = [&First, &Last](double P, double Q)
			{
				if (FMath::IsNearlyZero(P)) return Q >= 0.0;
				const double T = Q / P;
				if (P < 0.0) First = FMath::Max(First, T);
				else Last = FMath::Min(Last, T);
				return First <= Last;
			};
			if (!Clip(-Delta.X, A.X) || !Clip(Delta.X, Size.X - A.X) ||
				!Clip(-Delta.Y, A.Y) || !Clip(Delta.Y, Size.Y - A.Y)) return false;
			const FVector2D Original = A;
			A = Original + Delta * First;
			B = Original + Delta * Last;
			return true;
		}
	}
	using namespace OverlayDetail;

	UCanvas* ResolveSceneCanvas(AHUD* HUD, UCanvas* ForegroundCanvas)
	{
		if (!IsValid(HUD)) return nullptr;
		// AHUD::Canvas is protected, but is a reflected UPROPERTY valid during PostRender.
		static const FObjectPropertyBase* CanvasProperty = FindFProperty<FObjectPropertyBase>(AHUD::StaticClass(), TEXT("Canvas"));
		if (!CanvasProperty || CanvasProperty->PropertyClass != UCanvas::StaticClass()) return nullptr;
		UCanvas* SceneCanvas = Cast<UCanvas>(CanvasProperty->GetObjectPropertyValue_InContainer(HUD));
		return SceneCanvas != ForegroundCanvas ? SceneCanvas : nullptr;
	}

	FOverlay::~FOverlay() { Stop(); }

	bool FOverlay::Start(APlayerController* Controller, const TArray<FNodeVisual>& Nodes)
	{
		Stop();
		if (!IsValid(Controller) || !Controller->IsLocalController()) return false;
		Icons.Reserve(16);
		for (int32 Index = 1; Index <= 16; ++Index)
		{
			const FString Path = FString::Printf(TEXT("/PathFinder2/PipeXRay/T_PipeXRay_%02d.T_PipeXRay_%02d"), Index, Index);
			Icons.Emplace(LoadObject<UTexture2D>(nullptr, *Path));
			if (!Icons.Last().IsValid()) { Stop(); return false; }
		}
		Owner = Controller;
		Visuals = &Nodes;
		RenderHandle = AHUD::OnHUDPostRender.AddRaw(this, &FOverlay::Draw);
		return RenderHandle.IsValid();
	}

	void FOverlay::Stop()
	{
		if (RenderHandle.IsValid()) AHUD::OnHUDPostRender.Remove(RenderHandle);
		RenderHandle.Reset();
		Visuals = nullptr;
		Owner.Reset();
		Icons.Reset();
	}

	void FOverlay::Draw(AHUD* HUD, UCanvas* ForegroundCanvas)
	{
		APlayerController* Controller = Owner.Get();
		if (!Controller || Controller->GetHUD() != HUD || !HUD || !Visuals) return;
		UCanvas* Canvas = ResolveSceneCanvas(HUD, ForegroundCanvas);
		if (!Canvas || !Canvas->Canvas || !Canvas->SceneView || Canvas->SizeX <= 0 || Canvas->SizeY <= 0) return;
		const FSceneView& View = *Canvas->SceneView;
		const FVector Eye = View.ViewMatrices.GetViewOrigin();
		const FVector Forward = View.GetViewDirection();
		const double NearDistance = FMath::Max(0.01, static_cast<double>(View.NearClippingDistance));
		const FVector2D ViewSize(Canvas->SizeX, Canvas->SizeY);
		struct FLabel { const FNodeVisual* Node; FVector2D Marker; FVector2D Direction; };
		TArray<FLabel> Labels;
		const double GradientPhase = FMath::Fmod(FPlatformTime::Seconds() * 20.0, 96.0);

		for (const FNodeVisual& Node : *Visuals)
		{
			if (Node.Bounds.IsValid && !View.ViewFrustum.IntersectBox(Node.Bounds.GetCenter(), Node.Bounds.GetExtent() + FVector(20.0))) continue;
			FVector2D Marker(0, 0), Direction(1, 0);
			double BestLength = 0.0;
			FVector2D SideNormal = FVector2D::ZeroVector;
			FVector2D PreviousEnd = FVector2D::ZeroVector;
			FVector2D PreviousSide = FVector2D::ZeroVector;
			int32 BestSegmentDistance = MAX_int32;
			bool bPreviousVisible = false;
			double ScreenDistance = 0.0;
			for (int32 Index = 1; Index < Node.Points.Num(); ++Index)
			{
				FVector A = Node.Points[Index - 1], B = Node.Points[Index];
				FVector2D ScreenA, ScreenB;
				if (!ClipNear(A, B, Eye, Forward, NearDistance)) { bPreviousVisible = false; continue; }
				const FVector ProjectedA = Canvas->Project(A, false), ProjectedB = Canvas->Project(B, false);
				ScreenA = FVector2D(ProjectedA.X, ProjectedA.Y);
				ScreenB = FVector2D(ProjectedB.X, ProjectedB.Y);
				if (!ClipScreen(ScreenA, ScreenB, ViewSize)) { bPreviousVisible = false; continue; }
				const FVector2D Delta = ScreenB - ScreenA;
				const double Length = Delta.Size();
				if (Length < 0.01) continue;
				const FVector2D Unit = Delta / Length;
				FVector2D Normal(-Unit.Y, Unit.X);
				FVector2D NextSide = Normal;
				if (SideNormal.IsNearlyZero())
				{
					if (NextSide.Y < 0.0 || (FMath::IsNearlyZero(NextSide.Y) && NextSide.X < 0.0)) NextSide *= -1.0;
				}
				else if (FVector2D::DotProduct(NextSide, SideNormal) < 0.0) NextSide *= -1.0;
				SideNormal = NextSide;
				if (Normal.Y < 0.0 || (FMath::IsNearlyZero(Normal.Y) && Normal.X < 0.0)) Normal *= -1.0;
				const float Fill = FMath::Clamp(Node.FillFraction, 0.0f, 1.0f);
				Canvas->K2_DrawLine(ScreenA, ScreenB, 14.0f, Rim);
				Canvas->K2_DrawLine(ScreenA, ScreenB, 10.0f, Empty);
				if (Fill > 0.0f)
				{
					const FVector2D Offset = Normal * (5.0f * (1.0f - Fill));
					Canvas->K2_DrawLine(ScreenA + Offset, ScreenB + Offset, 10.0f * Fill, Fluid);
				}
				const float Flow = Node.SignedFlow * Node.SplineFlowDirection;
				if ((Node.DisplayStates.Current & (Flag(EState::ThroughFlow) | Flag(EState::Trickle))) && FMath::Abs(Flow) > 0.00001f)
				{
					const float Sign = FMath::Sign(Flow);
					const FVector2D FlowUnit = Unit * Sign;
					const FVector2D Wing(-FlowUnit.Y, FlowUnit.X);
					const double Phase = FMath::Fmod(FPlatformTime::Seconds() * 35.0, 50.0);
					for (double D = Sign > 0 ? Phase : 50.0 - Phase; D < Length; D += 50.0)
					{
						const FVector2D Tip = ScreenA + Unit * D;
						Canvas->K2_DrawLine(Tip - FlowUnit * 4.0 + Wing * 3.0, Tip, 1.5f, FLinearColor::White);
						Canvas->K2_DrawLine(Tip - FlowUnit * 4.0 - Wing * 3.0, Tip, 1.5f, FLinearColor::White);
					}
				}
				if (Node.bIsPipe)
				{
					const FVector2D Start = ScreenA + SideNormal * 18.0;
					const FVector2D End = ScreenB + SideNormal * 18.0;
					const FLinearColor Track = Node.FlowFraction >= 0.0f ? Empty : FLinearColor(0.38f, 0.22f, 0.38f, 0.95f);
					const float Fraction = FMath::Clamp(Node.FlowFraction, 0.0f, 1.0f);
					if (bPreviousVisible && FVector2D::Distance(PreviousEnd, ScreenA) < 1.0)
					{
						const FVector2D JoinStart = PreviousEnd + PreviousSide * 18.0;
						Canvas->K2_DrawLine(JoinStart, Start, 14.0f, Rim);
						Canvas->K2_DrawLine(JoinStart, Start, 10.0f, Track);
						if (Fraction > 0.0f)
							Canvas->K2_DrawLine(JoinStart, Start, 10.0f * Fraction, FLinearColor(1.0f, 0.38f, 0.04f));
					}
					Canvas->K2_DrawLine(Start, End, 14.0f, Rim);
					Canvas->K2_DrawLine(Start, End, 10.0f, Track);
					if (Fraction > 0.0f)
					{
						const double DirectionSign = Flow > 0.00001f ? 1.0 : Flow < -0.00001f ? -1.0 : 0.0;
						const double Phase = GradientPhase * DirectionSign;
						for (double D = 0.0; D < Length; D += 12.0)
						{
							const float Wave = 0.5f + 0.5f * FMath::Sin(static_cast<float>((ScreenDistance + D - Phase) * PI / 48.0));
							const FLinearColor Color = FMath::Lerp(FLinearColor(0.75f, 0.18f, 0.02f), FLinearColor(1.0f, 0.65f, 0.08f), Wave);
							Canvas->K2_DrawLine(Start + Unit * D, Start + Unit * FMath::Min(D + 12.0, Length), 10.0f * Fraction, Color);
						}
					}
				}
				PreviousEnd = ScreenB;
				PreviousSide = SideNormal;
				bPreviousVisible = true;
				ScreenDistance += Length;
				const int32 SegmentDistance = FMath::Abs(2 * Index - Node.Points.Num());
				if (SegmentDistance < BestSegmentDistance) { BestSegmentDistance = SegmentDistance; BestLength = Length; Marker = (ScreenA + ScreenB) * 0.5; Direction = Unit; }
			}
			if (Node.Points.Num() < 2 && FVector::DotProduct(Node.Anchor - Eye, Forward) >= NearDistance)
			{
				const FVector Projected = Canvas->Project(Node.Anchor, false);
				Marker = FVector2D(Projected.X, Projected.Y);
				if (Marker.X >= 0 && Marker.Y >= 0 && Marker.X <= ViewSize.X && Marker.Y <= ViewSize.Y)
				{
					BestLength = 1.0;
					Canvas->K2_DrawLine(Marker - FVector2D(7, 0), Marker + FVector2D(7, 0), 8.0f, Rim);
					Canvas->K2_DrawLine(Marker - FVector2D(0, 7), Marker + FVector2D(0, 7), 8.0f, Rim);
					Canvas->K2_DrawLine(Marker - FVector2D(6, 0), Marker + FVector2D(6, 0), 3.0f, Fluid);
					Canvas->K2_DrawLine(Marker - FVector2D(0, 6), Marker + FVector2D(0, 6), 3.0f, Fluid);
				}
			}
			if (BestLength <= 0.0) continue;
			Labels.Add({&Node, Marker, Direction});
		}

		const auto CountIcons = [&](const FNodeVisual& Node)
		{
			int32 Count = 0;
			for (int32 Bit = 0; Bit < 16; ++Bit) if ((Node.DisplayStates.Current & (1u << Bit)) && Icons[Bit].IsValid()) ++Count;
			return Count;
		};
		const auto DrawIcons = [&](const FLabel& Label, FVector2D Position, float Size, bool bWideSpacing)
		{
			for (size_t PriorityIndex = 0; PriorityIndex < IconDisplayPriority.size(); ++PriorityIndex)
			{
				const EState State = IconDisplayPriority[PriorityIndex];
				const uint8 Bit = static_cast<uint8>(State);
				const size_t Priority = PriorityIndex + 1;
				const FLinearColor IconColor = Priority <= RedPriorityThrough
					? OverlayDetail::PriorityRed
					: Priority <= YellowPriorityThrough
						? OverlayDetail::PriorityYellow
						: OverlayDetail::PriorityGreen;
				if (!(Label.Node->DisplayStates.Current & (1u << Bit)) || !Icons[Bit].IsValid()) continue;
				float Angle = 0.0f;
				if (State == EState::ThroughFlow && !FMath::IsNearlyZero(Label.Node->DisplayFlowDirection))
				{
					const FVector2D FlowDirection = Label.Direction * FMath::Sign(Label.Node->DisplayFlowDirection);
					Angle = FMath::RadiansToDegrees(FMath::Atan2(FlowDirection.Y, FlowDirection.X));
				}
				Canvas->K2_DrawTexture(Icons[Bit].Get(), Position, FVector2D(Size, Size), FVector2D::ZeroVector, FVector2D::UnitVector, IconColor, BLEND_Translucent, Angle);
				Position.X += Size * (bWideSpacing ? 1.25f : 1.0f);
			}
		};
		if (!bDetailed)
		{
			for (const FLabel& Label : Labels)
			{
				const int32 Count = CountIcons(*Label.Node);
				if (Count == 0) continue;
				// Include rotated texture bounds and breathing room for the shared dark backing.
				constexpr double MarginRatio = 0.207107 + 0.12;
				const double RowRatio = 1.0 + (Count - 1) * 1.25;
				const double Size = FMath::Min(static_cast<double>(IconSize), FMath::Min(ViewSize.X / (RowRatio + 2.0 * MarginRatio), ViewSize.Y / (1.0 + 2.0 * MarginRatio)));
				const double Margin = Size * MarginRatio;
				const FVector2D Position(
					FMath::Clamp(Label.Marker.X - RowRatio * Size * 0.5, Margin, ViewSize.X - RowRatio * Size - Margin),
					FMath::Clamp(Label.Marker.Y - Size - 8.0, Margin, ViewSize.Y - Size - Margin));
				const float BackingWidth = static_cast<float>(RowRatio * Size + 2.0 * Margin);
				const float BackingHeight = static_cast<float>(Size + 2.0 * Margin);
				const FVector2D BackingTopLeft(Position.X - static_cast<float>(Margin), Position.Y - static_cast<float>(Margin));
				FCanvasTileItem Backing(BackingTopLeft, FVector2D(BackingWidth, BackingHeight), Rim);
				Backing.BlendMode = SE_BLEND_Translucent;
				Canvas->DrawItem(Backing);
				DrawIcons(Label, Position, static_cast<float>(Size), true);
			}
			return;
		}

		// Use a coarse occupancy grid and a fixed set of nearby positions. This keeps
		// placement bounded even for large networks; crowded views may still overlap.
		constexpr float CellSize = 64.0f;
		const int32 Columns = FMath::Max(1, FMath::CeilToInt(ViewSize.X / CellSize));
		const int32 Rows = FMath::Max(1, FMath::CeilToInt(ViewSize.Y / CellSize));
		TMap<int64, int32> Occupancy;
		UFont* Font = UEngine::GetSmallFont();
		if (!Font) return;
		for (const FLabel& Label : Labels)
		{
			const FNodeVisual& Node = *Label.Node;
			const FVector2D Marker = Label.Marker;
			const int32 Count = CountIcons(Node);
			TArray<FString> Lines;
			Node.Detail.ParseIntoArrayLines(Lines);
			float TextWidth = 0.0f, LineHeight = 0.0f;
			for (const FString& Line : Lines)
			{
				const FVector2D Extent = Canvas->K2_TextSize(Font, Line, FVector2D(1, 1));
				TextWidth = FMath::Max(TextWidth, static_cast<float>(Extent.X));
				LineHeight = FMath::Max(LineHeight, static_cast<float>(Extent.Y));
			}
			const float Width = FMath::Max(TextWidth, Count * IconSize) + 12.0f;
			const float Height = Lines.Num() * LineHeight + (Count > 0 ? IconSize : 0.0f) + 10.0f;
			const FVector2D Offsets[] = { FVector2D(12, -Height - 12), FVector2D(12, 12), FVector2D(-Width - 12, -Height - 12), FVector2D(-Width - 12, 12), FVector2D(-Width * .5, -Height - 20), FVector2D(-Width * .5, 20), FVector2D(24, -Height * .5), FVector2D(-Width - 24, -Height * .5) };
			FVector2D Best = Marker;
			int32 BestScore = MAX_int32;
			auto CellBounds = [&](const FVector2D& Position, int32& Left, int32& Top, int32& Right, int32& Bottom)
			{
				Left = FMath::Clamp(FMath::FloorToInt(Position.X / CellSize), 0, Columns - 1);
				Top = FMath::Clamp(FMath::FloorToInt(Position.Y / CellSize), 0, Rows - 1);
				Right = FMath::Clamp(FMath::FloorToInt((Position.X + Width) / CellSize), 0, Columns - 1);
				Bottom = FMath::Clamp(FMath::FloorToInt((Position.Y + Height) / CellSize), 0, Rows - 1);
			};
			for (const FVector2D& Offset : Offsets)
			{
				const FVector2D Position(FMath::Clamp(Marker.X + Offset.X, 0.0, FMath::Max(0.0, ViewSize.X - Width)), FMath::Clamp(Marker.Y + Offset.Y, 0.0, FMath::Max(0.0, ViewSize.Y - Height)));
				int32 Left, Top, Right, Bottom, Score = 0;
				CellBounds(Position, Left, Top, Right, Bottom);
				for (int32 Row = Top; Row <= Bottom; ++Row) for (int32 Col = Left; Col <= Right; ++Col) Score += Occupancy.FindRef(static_cast<int64>(Row) * Columns + Col);
				if (Score < BestScore) { BestScore = Score; Best = Position; }
				if (Score == 0) break;
			}
			int32 Left, Top, Right, Bottom;
			CellBounds(Best, Left, Top, Right, Bottom);
			for (int32 Row = Top; Row <= Bottom; ++Row) for (int32 Col = Left; Col <= Right; ++Col) ++Occupancy.FindOrAdd(static_cast<int64>(Row) * Columns + Col);
			const FVector2D Nearest(FMath::Clamp(Marker.X, Best.X, Best.X + Width), FMath::Clamp(Marker.Y, Best.Y, Best.Y + Height));
			Canvas->K2_DrawLine(Marker, Nearest, 1.5f, FLinearColor::White);
			Canvas->K2_DrawLine(Best + FVector2D(0, Height * .5f), Best + FVector2D(Width, Height * .5f), Height, Rim);
			const float Y = Best.Y + 5.0f;
			DrawIcons(Label, FVector2D(Best.X + 6.0f, Y), IconSize, false);
			float TextY = Y + (Count > 0 ? IconSize : 0.0f);
			for (const FString& Line : Lines)
			{
				Canvas->K2_DrawText(Font, Line, FVector2D(Best.X + 6.0f, TextY), FVector2D(1, 1), FLinearColor::White, 0.0f, FLinearColor::Black, FVector2D(1, 1), false, false, true, FLinearColor::Black);
				TextY += LineHeight;
			}
		}
	}
}
