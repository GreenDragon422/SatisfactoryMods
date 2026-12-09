#include "GeographMap.h"
#include "GeographPanel.h"
#include "GeographLog.h"

#include "GeographAreas.h"
#include "GeographIconPicker.h"
#include "GeographTerrain.h"
#include "Engine/Texture2D.h"
#include "Styling/SlateBrush.h"
#include "Layout/Clipping.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Overlay.h"
#include "Components/OverlaySlot.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Border.h"
#include "Engine/World.h"
#include "FGMapManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Layout/WidgetPath.h"
#include "Rendering/SlateRenderer.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "UObject/UObjectIterator.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
constexpr double West = GeographMapBounds::West;
constexpr double East = GeographMapBounds::East;
constexpr double North = GeographMapBounds::North;
constexpr double South = GeographMapBounds::South;
constexpr double BaseSpacing = 800.0;
constexpr int32 MaxSamples = 4096;

double SampleGrid(double Width, double Height, int32& NX, int32& NY)
{
    double Step = BaseSpacing * FMath::Max(1, FMath::CeilToInt(FMath::Sqrt((Width / BaseSpacing + 1) * (Height / BaseSpacing + 1) / MaxSamples)));
    do
    {
        NX = FMath::Max(1, FMath::CeilToInt(Width / Step));
        NY = FMath::Max(1, FMath::CeilToInt(Height / Step));
        if (static_cast<int64>(NX) * NY <= MaxSamples) break;
        Step *= 2;
    } while (true);
    return Step;
}

FVector2D ToWorld(const FVector2D& Local, const FVector2D& Size)
{
    const double X = Size.X > 0 ? FMath::Clamp(Local.X / Size.X, 0.0, 1.0) : 0.0;
    const double Y = Size.Y > 0 ? FMath::Clamp(Local.Y / Size.Y, 0.0, 1.0) : 0.0;
    return FVector2D(FMath::Lerp(West, East, X), FMath::Lerp(North, South, Y));
}

FVector2D ToLocal(const FVector2D& World, const FVector2D& Size)
{
    return FVector2D((World.X - West) / (East - West) * Size.X, (World.Y - North) / (South - North) * Size.Y);
}

void Bounds(const FVector2D& A, const FVector2D& B, FVector2D& Min, FVector2D& Max)
{
    Min = FVector2D(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y));
    Max = FVector2D(FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y));
}

void Outline(FSlateWindowElementList& Elements, int32 Layer, const FGeometry& Geometry,
    const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness = 2.0f)
{
    TArray<FVector2D> Points;
    Points.Add(Geometry.LocalToAbsolute(A)); Points.Add(Geometry.LocalToAbsolute(FVector2D(B.X, A.Y)));
    Points.Add(Geometry.LocalToAbsolute(B)); Points.Add(Geometry.LocalToAbsolute(FVector2D(A.X, B.Y)));
    Points.Add(Geometry.LocalToAbsolute(A));
    FSlateDrawElement::MakeLines(Elements, Layer, FPaintGeometry(), Points,
        ESlateDrawEffect::None, Color, true, Thickness);
}
}

namespace Geograph::Map
{
class FPointerObserver final : public IInputProcessor
{
public:
    explicit FPointerObserver(UGeographMap* InMap) : Map(InMap) {}
    virtual void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
    virtual bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent& Event) override
    {
        if (UGeographMap* Widget = Map.Get()) { Widget->UpdatePointerPosition(Event.GetScreenSpacePosition()); Widget->SchedulePointerRefresh(); }
        return false;
    }
    virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication&, const FPointerEvent& Event, const FPointerEvent*) override
    {
        if (UGeographMap* Widget = Map.Get()) { Widget->UpdatePointerPosition(Event.GetScreenSpacePosition()); Widget->SchedulePointerRefresh(); }
        return false;
    }
    virtual bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& Event) override
    {
        if (UGeographMap* Widget = Map.Get()) { Widget->UpdatePointerPosition(Event.GetScreenSpacePosition()); Widget->SchedulePointerRefresh(); }
        return false;
    }
    virtual bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& Event) override
    {
        if (UGeographMap* Widget = Map.Get()) { Widget->UpdatePointerPosition(Event.GetScreenSpacePosition()); Widget->SchedulePointerRefresh(); }
        return false;
    }
    virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent&) override
    {
        if (UGeographMap* Widget = Map.Get()) Widget->SchedulePointerRefresh();
        return false;
    }
    virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent&) override
    {
        if (UGeographMap* Widget = Map.Get()) Widget->SchedulePointerRefresh();
        return false;
    }
private:
    TWeakObjectPtr<UGeographMap> Map;
};
}

void GeographInstallMap(UUserWidget* MapWidget)
{
    if (!MapWidget || !MapWidget->WidgetTree) { UE_LOG(LogGeograph, Warning, TEXT("Map.Install missing widget or tree")); return; }
    UWidget* Map = MapWidget->WidgetTree->FindWidget(TEXT("mMap"));
    int32 Index = INDEX_NONE;
    UOverlay* Parent = Map ? Cast<UOverlay>(UWidgetTree::FindWidgetParent(Map, Index)) : nullptr;
    if (!Parent) { UE_LOG(LogGeograph, Warning, TEXT("Map.Install missing mMap overlay parent map=%d"), IsValid(Map)); return; }
    for (UWidget* Child : Parent->GetAllChildren()) if (Cast<UGeographMap>(Child)) return;
    UGeographMap* Layer = CreateWidget<UGeographMap>(MapWidget, UGeographMap::StaticClass(), TEXT("GeographMap"));
    if (!Layer) { UE_LOG(LogGeograph, Warning, TEXT("Map.Install create widget failed")); return; }
    Layer->SetMapOwner(MapWidget);
    if (UOverlaySlot* Slot = Parent->AddChildToOverlay(Layer))
    {
        Slot->SetPadding(FMargin(0));
        Slot->SetHorizontalAlignment(HAlign_Fill);
        Slot->SetVerticalAlignment(VAlign_Fill);
        UE_LOG(LogGeograph, Display, TEXT("Map.Install success parent=%s index=%d"), *Parent->GetPathName(), Index);
    }
    else UE_LOG(LogGeograph, Warning, TEXT("Map.Install add overlay child failed"));
}

UGeographMap* UGeographMap::Find(const UObject* Context)
{
    const UUserWidget* Container = Cast<UUserWidget>(Context);
    if (!Container) return nullptr;
    TFunction<UGeographMap*(const UUserWidget*)> FindInTree = [&FindInTree](const UUserWidget* Widget) -> UGeographMap*
    {
        if (!Widget->WidgetTree) return nullptr;
        TArray<UWidget*> Widgets;
        Widget->WidgetTree->GetAllWidgets(Widgets);
        for (UWidget* Child : Widgets)
        {
            if (UGeographMap* Map = Cast<UGeographMap>(Child)) return Map;
            if (UUserWidget* Nested = Cast<UUserWidget>(Child))
                if (UGeographMap* Map = FindInTree(Nested)) return Map;
        }
        return nullptr;
    };
    return FindInTree(Container);
}

void UGeographMap::NativeOnInitialized()
{
    Super::NativeOnInitialized();
    HitCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass());
    HitCanvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    WidgetTree->RootWidget = HitCanvas;
}

void UGeographMap::NativeConstruct()
{
    Super::NativeConstruct();
    UE_LOG(LogGeograph, Display, TEXT("Map.Construct visibility=%d parent=%s"), static_cast<int32>(GetVisibility()), *GetPathNameSafe(GetParent()));
    ForceVolatile(true);
    SetIsFocusable(true);
    SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    BindStore();
    if (FSlateApplication::IsInitialized())
    {
        PointerPosition = FSlateApplication::Get().GetCursorPos();
        bNeedInitialPointerPath = true;
        PointerObserver = MakeShared<Geograph::Map::FPointerObserver>(this);
        FSlateApplication::Get().RegisterInputPreProcessor(PointerObserver);
    }
}

void UGeographMap::NativeDestruct()
{
    UE_LOG(LogGeograph, Display, TEXT("Map.Destruct"));
    if (PointerRefreshHandle.IsValid() && FSlateApplication::IsInitialized()) FSlateApplication::Get().OnPostTick().Remove(PointerRefreshHandle);
    PointerRefreshHandle.Reset();
    if (PointerObserver && FSlateApplication::IsInitialized()) FSlateApplication::Get().UnregisterInputPreProcessor(PointerObserver);
    PointerObserver.Reset();
    if (bDragging || bNewArea) CancelSelection();
    if (AGeographAreas* Store = BoundStore.Get())
    {
        Store->OnAreasChanged.RemoveAll(this);
        Store->OnMutationResult.RemoveAll(this);
    }
    BoundStore.Reset();
    Super::NativeDestruct();
}

void UGeographMap::UpdatePointerPosition(FVector2D Position)
{
    PointerPosition = Position;
    bPointerOnMap = false;
    const UUserWidget* Owner = MapOwner.Get();
    const TSharedPtr<SWidget> MapWidget = Owner && Owner->IsVisible() ? Owner->GetCachedWidget() : nullptr;
    if (MapWidget && FSlateApplication::IsInitialized())
    {
        FSlateApplication& Slate = FSlateApplication::Get();
        const FWidgetPath Path = Slate.LocateWindowUnderMouse(Position, Slate.GetInteractiveTopLevelWindows());
        bPointerOnMap = Path.IsValid() && Path.ContainsWidget(MapWidget.Get());
    }
}

void UGeographMap::SchedulePointerRefresh()
{
    const UUserWidget* Owner = MapOwner.Get();
    if (PointerRefreshHandle.IsValid() || !Owner || !Owner->IsVisible() || !GetCachedWidget() || !FSlateApplication::IsInitialized()) return;
    PointerRefreshHandle = FSlateApplication::Get().OnPostTick().AddUObject(this, &UGeographMap::RefreshPointerAfterSlateTick);
}

void UGeographMap::RefreshPointerAfterSlateTick(float)
{
    FSlateApplication& Slate = FSlateApplication::Get();
    Slate.OnPostTick().Remove(PointerRefreshHandle);
    PointerRefreshHandle.Reset();
    UpdatePointerPosition(Slate.GetCursorPos());
}

void UGeographMap::BindStore()
{
    AGeographAreas* Store = AGeographAreas::Get(this);
    if (Store == BoundStore.Get()) return;
    if (AGeographAreas* Old = BoundStore.Get()) { Old->OnAreasChanged.RemoveAll(this); Old->OnMutationResult.RemoveAll(this); }
    BoundStore = Store;
    bHitTargetsDirty = true;
    if (Store) { Store->OnAreasChanged.AddUObject(this, &UGeographMap::OnAreasChanged); Store->OnMutationResult.AddUObject(this, &UGeographMap::OnMutationResult); }
}

void UGeographMap::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    BindStore();
    if (bHeatmap)
        if (UGeographTerrain* Terrain = UGeographTerrain::Get(this)) Terrain->PrepareHeatmap();
    RebuildHitTargets(Geometry);
}

void UGeographMap::RebuildHitTargets(const FGeometry& Geometry)
{
    if (!HitCanvas) return;
    const FVector2D Origin = Geometry.LocalToAbsolute(FVector2D::ZeroVector);
    const FVector2D Scale((Geometry.LocalToAbsolute(FVector2D(1, 0)) - Origin).Size(),
        (Geometry.LocalToAbsolute(FVector2D(0, 1)) - Origin).Size());
    if (!bHitTargetsDirty && HitTargetSize == Geometry.GetLocalSize() && HitTargetScale == Scale) return;
    HitTargetSize = Geometry.GetLocalSize(); HitTargetScale = Scale; bHitTargetsDirty = false;
    const AGeographAreas* Store = BoundStore.Get();
    const int32 Count = !bNewArea && !bPending && Store ? Store->GetAreas().Num() * 4 : 0;
    while (HitTargets.Num() < Count)
    {
        UBorder* Border = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass());
        Border->SetBrushColor(FLinearColor::Transparent);
        HitCanvas->AddChildToCanvas(Border);
        HitTargets.Add(Border);
    }
    const float X = 7.f / FMath::Max(Scale.X, 0.001), Y = 7.f / FMath::Max(Scale.Y, 0.001);
    for (int32 I = 0; I < HitTargets.Num(); ++I)
    {
        UBorder* Border = HitTargets[I];
        Border->SetVisibility(I < Count ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
        if (I >= Count) continue;
        const FGeographArea& Area = Store->GetAreas()[I / 4];
        const FVector2D Min = ToLocal(Area.Id == OriginalArea.Id && bDragging ? SelectionStart : Area.Min, FVector2D(1, 1));
        const FVector2D Max = ToLocal(Area.Id == OriginalArea.Id && bDragging ? SelectionEnd : Area.Max, FVector2D(1, 1));
        UCanvasPanelSlot* BorderCanvasSlot = CastChecked<UCanvasPanelSlot>(Border->Slot);
        switch (I % 4)
        {
        case 0: BorderCanvasSlot->SetAnchors(FAnchors(Min.X, Min.Y, Min.X, Max.Y)); break;
        case 1: BorderCanvasSlot->SetAnchors(FAnchors(Max.X, Min.Y, Max.X, Max.Y)); break;
        case 2: BorderCanvasSlot->SetAnchors(FAnchors(Min.X, Min.Y, Max.X, Min.Y)); break;
        default: BorderCanvasSlot->SetAnchors(FAnchors(Min.X, Max.Y, Max.X, Max.Y)); break;
        }
        // Unstretched dimensions are sizes; stretched dimensions are margins.
        if (I % 4 < 2) BorderCanvasSlot->SetOffsets(FMargin(-X, -Y, 2 * X, -Y));
        else BorderCanvasSlot->SetOffsets(FMargin(-X, -Y, -X, 2 * Y));
    }
}

void UGeographMap::BeginNewArea()
{
    if (bPending) return;
    bNewArea = true;
    SetCursor(EMouseCursor::Crosshairs);
    bHitTargetsDirty = true;
    SetVisibility(ESlateVisibility::Visible);
    SetKeyboardFocus();
    InvalidateLayoutAndVolatility();
}

bool UGeographMap::SelectArea(FGuid Id)
{
    if (bPending || bDragging) return false;
    const AGeographAreas* Store = AGeographAreas::Get(this);
    const FGeographArea* Area = Store ? Store->GetAreas().FindByPredicate([Id](const FGeographArea& Item) { return Item.Id == Id; }) : nullptr;
    if (!Area) return false;
    CancelSelection();
    OriginalArea = *Area;
    bHasSelection = true;
    bHitTargetsDirty = true;
    RestoreCurrent();
    return true;
}

void UGeographMap::SetHeatmap(bool bEnabled)
{
    UE_LOG(LogGeograph, Display, TEXT("Heat.Toggle enabled=%d"), bEnabled);
    bHeatmap = bEnabled;
    InvalidateLayoutAndVolatility();
    if (UOverlay* Parent = Cast<UOverlay>(GetParent()))
        for (UWidget* Child : Parent->GetAllChildren())
            if (UGeographHeatLayer* Heat = Cast<UGeographHeatLayer>(Child)) { Heat->RequestFogDiagnostics(); Heat->InvalidateLayoutAndVolatility(); }
}

void UGeographMap::SetHeatmapWholeMap(bool bWholeMap)
{
    bHeatmapWholeMap = bWholeMap;
    if (UOverlay* Parent = Cast<UOverlay>(GetParent()))
        for (UWidget* Child : Parent->GetAllChildren())
            if (UGeographHeatLayer* Heat = Cast<UGeographHeatLayer>(Child)) { Heat->RequestFogDiagnostics(); Heat->InvalidateLayoutAndVolatility(); }
}

void UGeographMap::SetHeatmapOpacity(float Opacity)
{
    HeatmapOpacity = FMath::IsFinite(Opacity) ? FMath::Clamp(Opacity, 0.f, 1.f) : 0.45f;
    UE_LOG(LogGeograph, Display, TEXT("Heat.Opacity value=%.3f"), HeatmapOpacity);
    if (UOverlay* Parent = Cast<UOverlay>(GetParent()))
        for (UWidget* Child : Parent->GetAllChildren())
            if (UGeographHeatLayer* Heat = Cast<UGeographHeatLayer>(Child)) { Heat->RequestFogDiagnostics(); Heat->InvalidateLayoutAndVolatility(); }
}

UGeographHeatLayer::UGeographHeatLayer(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/GeoGraph/M_GeographHeatmap.M_GeographHeatmap"));
    HeatMaterialAsset = Material.Object;
}

void UGeographHeatLayer::NativeConstruct()
{
    Super::NativeConstruct();
    UE_LOG(LogGeograph, Display, TEXT("Heat.Construct material=%s"), *GetPathNameSafe(HeatMaterialAsset));
    ForceVolatile(true);
    SetVisibility(ESlateVisibility::HitTestInvisible);
}

void UGeographHeatLayer::NativeDestruct()
{
    UE_LOG(LogGeograph, Display, TEXT("Heat.Destruct"));
    Super::NativeDestruct();
}

FReply UGeographMap::NativeOnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (bPending || Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    const FVector2D Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
    const FVector2D Origin = Geometry.LocalToAbsolute(FVector2D::ZeroVector);
    const double TX = 7.0 / FMath::Max((Geometry.LocalToAbsolute(FVector2D(1, 0)) - Origin).Size(), 0.001);
    const double TY = 7.0 / FMath::Max((Geometry.LocalToAbsolute(FVector2D(0, 1)) - Origin).Size(), 0.001);
    DragStart = ToWorld(Local, Geometry.GetLocalSize());
    DragEdges = 0; bMoving = false;
    const AGeographAreas* Store = AGeographAreas::Get(this);
    const TArray<FGeographArea>* Areas = Store ? &Store->GetAreas() : nullptr;
    if (Areas && !bNewArea)
    {
        for (int32 Index = Areas->Num() - 1; Index >= 0; --Index)
        {
            const FGeographArea& Area = (*Areas)[Index];
            const bool bSelected = OriginalArea.Id == Area.Id;
            const FVector2D A = ToLocal(bSelected ? SelectionStart : Area.Min, Geometry.GetLocalSize());
            const FVector2D B = ToLocal(bSelected ? SelectionEnd : Area.Max, Geometry.GetLocalSize());
            if (Local.X < A.X - TX || Local.X > B.X + TX || Local.Y < A.Y - TY || Local.Y > B.Y + TY) continue;
            if (FMath::Abs(Local.X - A.X) <= TX) DragEdges |= 1;
            else if (FMath::Abs(Local.X - B.X) <= TX) DragEdges |= 2;
            if (FMath::Abs(Local.Y - A.Y) <= TY) DragEdges |= 4;
            else if (FMath::Abs(Local.Y - B.Y) <= TY) DragEdges |= 8;
            if (!DragEdges) continue;
            OriginalArea = Area;
            SelectionStart = Area.Min; SelectionEnd = Area.Max;
            bMoving = Event.IsShiftDown();
            break;
        }
    }
    if (bNewArea)
    {
        SelectionStart = SelectionEnd = DragStart;
    }
    else if (!DragEdges) return FReply::Unhandled();
    DragMin = SelectionStart; DragMax = SelectionEnd;
    bHasSelection = true;
    bDragging = true;
    bDragThresholdPassed = false;
    MouseDownScreen = Event.GetScreenSpacePosition();
    bHitTargetsDirty = true;
    return FReply::Handled().CaptureMouse(TakeWidget()).SetUserFocus(TakeWidget());
}

FReply UGeographMap::NativeOnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (!bDragging)
    {
        if (bNewArea || bPending) return FReply::Unhandled();
        const FVector2D Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
        const FVector2D Origin = Geometry.LocalToAbsolute(FVector2D::ZeroVector);
        const double TX = 7.0 / FMath::Max((Geometry.LocalToAbsolute(FVector2D(1, 0)) - Origin).Size(), 0.001);
        const double TY = 7.0 / FMath::Max((Geometry.LocalToAbsolute(FVector2D(0, 1)) - Origin).Size(), 0.001);
        HoverId.Invalidate();
        int32 Edges = 0;
        if (const AGeographAreas* Store = BoundStore.Get())
            for (int32 I = Store->GetAreas().Num() - 1; I >= 0; --I)
            {
                const FGeographArea& Area = Store->GetAreas()[I];
                const FVector2D A = ToLocal(Area.Min, Geometry.GetLocalSize()), B = ToLocal(Area.Max, Geometry.GetLocalSize());
                if (Local.X < A.X - TX || Local.X > B.X + TX || Local.Y < A.Y - TY || Local.Y > B.Y + TY) continue;
                if (FMath::Abs(Local.X - A.X) <= TX) Edges |= 1; else if (FMath::Abs(Local.X - B.X) <= TX) Edges |= 2;
                if (FMath::Abs(Local.Y - A.Y) <= TY) Edges |= 4; else if (FMath::Abs(Local.Y - B.Y) <= TY) Edges |= 8;
                if (Edges) { HoverId = Area.Id; break; }
            }
        if (Edges)
        {
            SetCursor(Event.IsShiftDown() ? EMouseCursor::CardinalCross :
                ((Edges & 3) && (Edges & 12)) ? (((Edges == 5) || (Edges == 10)) ? EMouseCursor::ResizeSouthEast : EMouseCursor::ResizeSouthWest) :
                (Edges & 3) ? EMouseCursor::ResizeLeftRight : EMouseCursor::ResizeUpDown);
            InvalidateLayoutAndVolatility();
            return FReply::Handled();
        }
        InvalidateLayoutAndVolatility();
        return FReply::Unhandled();
    }
    if (!bNewArea && !bDragThresholdPassed)
    {
        if (!FSlateApplication::Get().HasTraveledFarEnoughToTriggerDrag(Event, MouseDownScreen)) return FReply::Handled();
        bDragThresholdPassed = true;
    }
    const FVector2D Point = ToWorld(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()), Geometry.GetLocalSize());
    const FVector2D PreviousStart = SelectionStart, PreviousEnd = SelectionEnd;
    if (bNewArea)
    {
        SelectionEnd = Point;
    }
    else if (OriginalArea.Id.IsValid())
    {
        if (bMoving)
        {
            FVector2D Delta = Point - DragStart;
            Delta.X = FMath::Clamp(Delta.X, West - DragMin.X, East - DragMax.X);
            Delta.Y = FMath::Clamp(Delta.Y, North - DragMin.Y, South - DragMax.Y);
            SelectionStart = DragMin + Delta; SelectionEnd = DragMax + Delta;
        }
        else
        {
            const FVector2D Delta = Point - DragStart;
            SelectionStart = DragMin; SelectionEnd = DragMax;
            if (DragEdges & 1) SelectionStart.X = FMath::Clamp(DragMin.X + Delta.X, West, DragMax.X - 1.0);
            if (DragEdges & 2) SelectionEnd.X = FMath::Clamp(DragMax.X + Delta.X, DragMin.X + 1.0, East);
            if (DragEdges & 4) SelectionStart.Y = FMath::Clamp(DragMin.Y + Delta.Y, North, DragMax.Y - 1.0);
            if (DragEdges & 8) SelectionEnd.Y = FMath::Clamp(DragMax.Y + Delta.Y, DragMin.Y + 1.0, South);
        }
    }
    if (SelectionStart != PreviousStart || SelectionEnd != PreviousEnd) bHitTargetsDirty = true;
    InvalidateLayoutAndVolatility();
    return FReply::Handled();
}

FReply UGeographMap::NativeOnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
    if (!bDragging || Event.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
    NativeOnMouseMove(Geometry, Event);
    bDragging = false;
    bHitTargetsDirty = true;
    if (bNewArea)
    {
        bNewArea = false;
        SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        FGeographArea Area;
        Area.Id = FGuid::NewGuid(); Area.Name = TEXT("New Area");
        Bounds(SelectionStart, SelectionEnd, Area.Min, Area.Max);
        if (Area.Max.X - Area.Min.X >= 1 && Area.Max.Y - Area.Min.Y >= 1) CommitArea(Area, true);
        else if (OriginalArea.Id.IsValid()) { bHasSelection = true; OnAreasChanged(); }
        else CancelSelection();
    }
    else if (OriginalArea.Id.IsValid() && !bDragThresholdPassed)
    {
        const FVector2D Local = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
        const FVector2D Size = Geometry.GetLocalSize();
        if (Local.X >= 0 && Local.Y >= 0 && Local.X < Size.X && Local.Y < Size.Y)
        {
            for (UObject* Outer = MapOwner.Get(); Outer; Outer = Outer->GetOuter())
            {
                UUserWidget* Container = Cast<UUserWidget>(Outer);
                UGeographPanelHost* Host = Container && Container->WidgetTree
                    ? Cast<UGeographPanelHost>(Container->WidgetTree->FindWidget(TEXT("GeographPanelHost"))) : nullptr;
                if (Host && Host->OwnsMap(this))
                {
                    Host->OpenArea(OriginalArea.Id);
                    break;
                }
            }
        }
    }
    else if (OriginalArea.Id.IsValid())
    {
        FGeographArea Updated = OriginalArea;
        Bounds(SelectionStart, SelectionEnd, Updated.Min, Updated.Max);
        if (Updated.Min != OriginalArea.Min || Updated.Max != OriginalArea.Max) CommitArea(Updated, false);
        else OnAreasChanged();
    }
    ResetCursor();
    InvalidateLayoutAndVolatility();
    return FReply::Handled().ReleaseMouseCapture();
}

void UGeographMap::NativeOnMouseCaptureLost(const FCaptureLostEvent& Event)
{
    Super::NativeOnMouseCaptureLost(Event);
    if (bDragging) { if (bNewArea) CancelSelection(); else { bDragging = false; OnAreasChanged(); } }
    bDragging = false;
    bNewArea = false;
    ResetCursor();
    bHitTargetsDirty = true;
    SetVisibility(ESlateVisibility::SelfHitTestInvisible);
}

FReply UGeographMap::NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
    if (Event.GetKey() == EKeys::Escape && (bDragging || bNewArea))
    {
        if (bNewArea) CancelSelection(); else { bDragging = false; OnAreasChanged(); }
        bNewArea = false; bHitTargetsDirty = true;
        ResetCursor();
        SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        return FReply::Handled().ReleaseMouseCapture();
    }
    return Super::NativeOnKeyDown(Geometry, Event);
}

void UGeographMap::NativeOnMouseLeave(const FPointerEvent& Event)
{
    Super::NativeOnMouseLeave(Event);
    if (!bDragging) { ResetCursor(); HoverId.Invalidate(); InvalidateLayoutAndVolatility(); }
}

bool UGeographMap::SaveSelection(const FString& Name, int32 IconID)
{
    if (bPending || bNewArea || !bHasSelection || !OriginalArea.Id.IsValid() || !FMath::IsFinite(SelectionStart.X) || !FMath::IsFinite(SelectionStart.Y) ||
        !FMath::IsFinite(SelectionEnd.X) || !FMath::IsFinite(SelectionEnd.Y)) return false;
    FVector2D Min, Max;
    Bounds(SelectionStart, SelectionEnd, Min, Max);
    FGeographArea Updated = OriginalArea;
    Updated.Name = Name; Updated.Min = Min; Updated.Max = Max; Updated.IconID = IconID;
    return CommitArea(Updated, false);
}

bool UGeographMap::DeleteSelection()
{
    if (bPending || bNewArea || !OriginalArea.Id.IsValid()) return false;
    BindStore();
    bPending = true; bPendingDelete = true; PendingId = OriginalArea.Id; bHitTargetsDirty = true;
    const bool bSent = AGeographAreas::RequestDelete(this, OriginalArea);
    if (!bSent) { bPending = false; bPendingDelete = false; OnAreasChanged(); return false; }
    if (GetWorld() && GetWorld()->GetNetMode() != NM_Client) { bPending = false; bPendingDelete = false; CancelSelection(); }
    return true;
}
bool UGeographMap::RenameSelected(const FString& Name) { return SaveSelection(Name, GetSelectionIcon()); }
bool UGeographMap::SetSelectedIcon(int32 IconID) { return SaveSelection(GetSelectionName(), IconID); }
bool UGeographMap::SetSelectedBorderColor(FLinearColor Color)
{
    if (bPending || bNewArea || !bHasSelection || !OriginalArea.Id.IsValid()) return false;
    FGeographArea Updated = OriginalArea;
    Updated.BorderColor = Color;
    return CommitArea(Updated, false);
}
FLinearColor UGeographMap::GetSelectionBorderColor() const { return OriginalArea.BorderColor; }

bool UGeographMap::CommitArea(const FGeographArea& Updated, bool bCreate)
{
    if (bPending) return false;
    BindStore();
    if (bCreate) PreviousAreaBeforeCreate = OriginalArea;
    bPending = true; bPendingDelete = false; PendingId = Updated.Id; bHitTargetsDirty = true;
    const bool bSent = bCreate ? AGeographAreas::RequestCreate(this, Updated) : AGeographAreas::RequestUpdate(this, OriginalArea, Updated);
    if (!bSent) { bPending = false; PreviousAreaBeforeCreate = FGeographArea(); if (bCreate && !OriginalArea.Id.IsValid()) CancelSelection(); else OnAreasChanged(); return false; }
    OriginalArea = Updated; SelectionStart = Updated.Min; SelectionEnd = Updated.Max; bHasSelection = true;
    if (GetWorld() && GetWorld()->GetNetMode() != NM_Client) { bPending = false; PreviousAreaBeforeCreate = FGeographArea(); OnAreasChanged(); }
    InvalidateLayoutAndVolatility();
    return true;
}

void UGeographMap::RestoreCurrent()
{
    SelectionStart = OriginalArea.Min; SelectionEnd = OriginalArea.Max;
    InvalidateLayoutAndVolatility();
}

void UGeographMap::OnAreasChanged()
{
    bHitTargetsDirty = true;
    if (bPending || (bDragging && !bNewArea) || !OriginalArea.Id.IsValid()) return;
    const AGeographAreas* Store = BoundStore.Get();
    const FGeographArea* Current = Store ? Store->GetAreas().FindByPredicate([this](const FGeographArea& Area) { return Area.Id == OriginalArea.Id; }) : nullptr;
    if (bNewArea)
    {
        if (Current) OriginalArea = *Current;
        else { OriginalArea = FGeographArea(); bHasSelection = false; }
        InvalidateLayoutAndVolatility();
        return;
    }
    if (Current) { OriginalArea = *Current; RestoreCurrent(); }
    else CancelSelection();
}

void UGeographMap::OnMutationResult(FGuid Id, bool bAccepted, const FGeographArea& Current)
{
    if (!bPending || Id != PendingId) return;
    const bool bDeleted = bPendingDelete && bAccepted;
    bPending = false; bPendingDelete = false; PendingId.Invalidate(); bHitTargetsDirty = true;
    if (!bAccepted && PreviousAreaBeforeCreate.Id.IsValid())
    {
        OriginalArea = PreviousAreaBeforeCreate; bHasSelection = true; OnAreasChanged();
    }
    else if (bDeleted || !Current.Id.IsValid()) CancelSelection();
    else { OriginalArea = Current; bHasSelection = true; RestoreCurrent(); }
    PreviousAreaBeforeCreate = FGeographArea();
}
void UGeographMap::CancelSelection()
{
    if (bNewArea && OriginalArea.Id.IsValid())
    {
        bDragging = false; bNewArea = false; bHasSelection = true; bHitTargetsDirty = true;
        SetVisibility(ESlateVisibility::SelfHitTestInvisible);
        OnAreasChanged();
        return;
    }
    OriginalArea = FGeographArea(); bHasSelection = false; bDragging = false; bNewArea = false; bHitTargetsDirty = true;
    SetVisibility(ESlateVisibility::SelfHitTestInvisible);
    InvalidateLayoutAndVolatility();
}
FString UGeographMap::GetSelectionName() const { return OriginalArea.Name; }
int32 UGeographMap::GetSelectionIcon() const { return OriginalArea.IconID; }

FString UGeographMap::GetSelectionSummary() const
{
    if (!bHasSelection) return TEXT("Click an area border to select it.");
    FVector2D Min, Max;
    Bounds(bNewArea ? OriginalArea.Min : SelectionStart, bNewArea ? OriginalArea.Max : SelectionEnd, Min, Max);
    const double Width = Max.X - Min.X, Height = Max.Y - Min.Y;
    if (Width < 1 || Height < 1) return TEXT("Drag to select an area.");
    auto* Terrain = UGeographTerrain::Get(this);
    if (!Terrain) return TEXT("Terrain data unavailable.");
    TArray<uint8> Fog;
    const bool bFogAvailable = Terrain->CaptureFog(Min, Max, Fog);
    if (bSummaryCached && SummaryTerrain.Get() == Terrain && SummaryMin == Min && SummaryMax == Max &&
        bSummaryFogAvailable == bFogAvailable && SummaryFog == Fog && !bSummaryBudgetPending &&
        SummaryHeightRevision == Terrain->GetHeightRevision())
        return CachedSummary;
    SummaryTerrain = Terrain;
    SummaryMin = Min;
    SummaryMax = Max;
    bSummaryFogAvailable = bFogAvailable;
    SummaryFog = MoveTemp(Fog);
    bSummaryBudgetPending = false;
    bSummaryCached = true;
    int32 NX, NY;
    const double Step = SampleGrid(Width, Height, NX, NY);
    TArray<uint8> Flat;
    Flat.Init(0, NX * NY);
    TArray<uint8> Under20;
    Under20.Init(0, NX * NY);
    int32 Known = 0;
    int32 Under20Degrees = 0;
    const float Under20SlopeThreshold = FMath::Tan(FMath::DegreesToRadians(20.0f));
    float Lowest = TNumericLimits<float>::Max(), Highest = -TNumericLimits<float>::Max();
    for (int32 Y = 0; Y < NY; ++Y) for (int32 X = 0; X < NX; ++X)
    {
        float H = 0, Slope = 0;
        const FVector2D A(Min.X + X * Width / NX, Min.Y + Y * Height / NY);
        const FVector2D B(Min.X + (X + 1) * Width / NX, Min.Y + (Y + 1) * Height / NY);
        if (Terrain->IsRevealed(A, B) && Terrain->Sample((A + B) * 0.5, H, Slope, &bSummaryBudgetPending))
        {
            ++Known; Lowest = FMath::Min(Lowest, H); Highest = FMath::Max(Highest, H);
            if (Slope < Under20SlopeThreshold) { ++Under20Degrees; Under20[Y * NX + X] = 1; }
            Flat[Y * NX + X] = Slope <= 0.1f ? 1 : 0;
        }
    }
    const auto LargestPatch = [NX, NY](TArray<uint8>& Cells)
    {
        int32 Largest = 0;
        TArray<int32> Queue;
        for (int32 I = 0; I < Cells.Num(); ++I)
        {
            if (Cells[I] != 1) continue;
            Queue.Reset(); Queue.Add(I); Cells[I] = 2;
            for (int32 Pos = 0; Pos < Queue.Num(); ++Pos)
            {
                const int32 Current = Queue[Pos], X = Current % NX, Y = Current / NX;
                const FIntPoint Neighbors[] = { {X-1,Y}, {X+1,Y}, {X,Y-1}, {X,Y+1} };
                for (const FIntPoint& N : Neighbors)
                    if (N.X >= 0 && N.X < NX && N.Y >= 0 && N.Y < NY && Cells[N.Y * NX + N.X] == 1)
                    { Cells[N.Y * NX + N.X] = 2; Queue.Add(N.Y * NX + N.X); }
            }
            Largest = FMath::Max(Largest, Queue.Num());
        }
        return Largest;
    };
    const int32 LargestFlat = LargestPatch(Flat);
    const int32 LargestUnder20 = LargestPatch(Under20);
    const double CellAreaM2 = (Width / NX) * (Height / NY) / 10000;
    const FString Coverage = FString::Printf(TEXT("%d/%d samples%s"), Known, NX * NY,
        Known < NX * NY || Step > BaseSpacing ? TEXT("; partial estimate") : TEXT(""));
    const double TotalAreaM2 = (Width / 100.0) * (Height / 100.0);
    if (!Known) CachedSummary = FString::Printf(TEXT("Dimensions: %.0f x %.0f m\nTotal area: %.0f m²\nHeight: pending or unseen\nCoverage: %s"), Width / 100, Height / 100, TotalAreaM2, *Coverage);
    else CachedSummary = FString::Printf(TEXT("Dimensions: %.0f x %.0f m\nTotal area: %.0f m²\nHeight differential: %.1f m\nLargest flat patch (≤10%% grade): ~%.0f m²\nSampled under 20°: %.1f%%\nLargest connected patch under 20°: ~%.0f m²\nCoverage: %s"),
        Width / 100, Height / 100, TotalAreaM2, (Highest - Lowest) / 100, LargestFlat * CellAreaM2,
        100.0 * Under20Degrees / Known, LargestUnder20 * CellAreaM2, *Coverage);
    SummaryHeightRevision = Terrain->GetHeightRevision();
    return CachedSummary;
}

void UGeographHeatLayer::NativeTick(const FGeometry& Geometry, float DeltaTime)
{
    Super::NativeTick(Geometry, DeltaTime);
    bHeatReady = false;
    const UGeographMap* Editor = nullptr;
    if (const UOverlay* Parent = Cast<UOverlay>(GetParent()))
    {
        for (UWidget* Child : Parent->GetAllChildren())
        {
            Editor = Cast<UGeographMap>(Child);
            if (Editor) { break; }
        }
    }
    UGeographTerrain* Terrain = UGeographTerrain::Get(this);
    const auto SetStatus = [this](int32 Status, const TCHAR* Message)
    {
        if (HeatStatus != Status) { HeatStatus = Status; if (Status != 4) DiagnosticPaintState = -1; UE_LOG(LogGeograph, Display, TEXT("Heat.Status %s"), Message); }
    };
    if (!Editor || !Editor->bHeatmap) { DiagnosticPaintState = -1; SetStatus(5, Editor ? TEXT("disabled") : TEXT("map editor missing")); return; }
    if (!Terrain || !Terrain->GetSlopeTexture() || !Terrain->GetThresholdTexture()) { SetStatus(0, TEXT("waiting for slope and threshold textures")); return; }
    AFGMapManager* Manager = AFGMapManager::Get(GetWorld());
    UTexture2D* Fog = Manager ? Manager->GetFogOfWarTexture() : nullptr;
    if (!Fog || Fog->GetSizeX() != 512 || Fog->GetSizeY() != 512) { if (HeatStatus != 1) UE_LOG(LogGeograph, Warning, TEXT("Heat.Fog invalid manager=%d path=%s size=%dx%d"), IsValid(Manager), *GetPathNameSafe(Fog), Fog ? Fog->GetSizeX() : 0, Fog ? Fog->GetSizeY() : 0); SetStatus(1, TEXT("fog texture missing or incompatible size")); return; }
    const int32 Bytes = Manager->GetFogOfWarRawData().Num();
    const EPixelFormat Format = Fog->GetPixelFormat();
    const bool bSingle = Format == PF_G8 && Bytes == 512 * 512;
    const bool bFour = (Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8) && Bytes == 512 * 512 * 4;
    if (!bSingle && !bFour) { if (HeatStatus != 2) UE_LOG(LogGeograph, Warning, TEXT("Heat.Fog incompatible format=%d bytes=%d"), static_cast<int32>(Format), Bytes); SetStatus(2, TEXT("fog format or byte count incompatible")); return; }
    if (!HeatMaterial && !bTriedMaterial)
    {
        bTriedMaterial = true;
        if (HeatMaterialAsset) HeatMaterial = UMaterialInstanceDynamic::Create(HeatMaterialAsset, this);
        if (HeatMaterial)
        {
            HeatMaterial->SetTextureParameterValue(TEXT("SlopeTexture"), Terrain->GetSlopeTexture());
            HeatMaterial->SetTextureParameterValue(TEXT("ThresholdTexture"), Terrain->GetThresholdTexture());
            HeatBrush.SetResourceObject(HeatMaterial);
            HeatBrush.DrawAs = ESlateBrushDrawType::Image;
        }
    }
    if (!HeatMaterial) { if (HeatStatus != 3) UE_LOG(LogGeograph, Warning, TEXT("Heat.Material unavailable asset=%s"), *GetPathNameSafe(HeatMaterialAsset)); SetStatus(3, TEXT("heatmap material unavailable")); return; }
    const bool bFogBindingChanged = BoundFogTexture != Fog || bBoundFourChannelFog != bFour;
    if (bFogBindingChanged || bFogDiagnosticsPending)
    {
        UE_LOG(LogGeograph, Display, TEXT("Heat.FogObserve bindingChanged=%d path=%s dimensions=%dx%d format=%d bytes=%d fourChannel=%d opacity=%.3f"), bFogBindingChanged, *Fog->GetPathName(), Fog->GetSizeX(), Fog->GetSizeY(), static_cast<int32>(Format), Bytes, bFour, Editor->HeatmapOpacity);
        const TArray<uint8>& RawFog = Manager->GetFogOfWarRawData();
        uint8 MinFog = 255, MaxFog = 0;
        for (int32 Sample = 0; Sample < 16; ++Sample) { const uint8 Value = RawFog[Sample * (Bytes - 1) / 15]; MinFog = FMath::Min(MinFog, Value); MaxFog = FMath::Max(MaxFog, Value); }
        UE_LOG(LogGeograph, Display, TEXT("Heat.FogSamples count=16 rawByteMin=%u rawByteMax=%u"), static_cast<uint32>(MinFog), static_cast<uint32>(MaxFog));
        bFogDiagnosticsPending = false;
        if (bFogBindingChanged)
        {
            BoundFogTexture = Fog;
            bBoundFourChannelFog = bFour;
            HeatMaterial->SetTextureParameterValue(TEXT("FogTexture"), Fog);
            HeatMaterial->SetScalarParameterValue(TEXT("FourChannelFog"), bFour ? 1.0f : 0.0f);
        }
    }
    bHeatReady = true;
    SetStatus(4, TEXT("ready to paint"));
}

int32 UGeographHeatLayer::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
    FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const
{
    const int32 Layer = Super::NativePaint(Args, Geometry, CullingRect, Elements, LayerId, Style, bParentEnabled) + 1;
    const UGeographMap* Editor = nullptr;
    const UOverlay* OverlayParent = Cast<UOverlay>(GetParent());
    if (OverlayParent)
    {
        for (UWidget* Child : OverlayParent->GetAllChildren())
        {
            Editor = Cast<UGeographMap>(Child);
            if (Editor) { break; }
        }
    }
    if (Editor && Editor->bHeatmap && bHeatReady &&
        (Editor->bHeatmapWholeMap || (Editor->bHasSelection && Editor->OriginalArea.Id.IsValid())))
    {
        if (!Editor->bHeatmapWholeMap && !Editor->bDragging && (!bHasDiagnosticSelection || DiagnosticSelectionId != Editor->OriginalArea.Id ||
            DiagnosticSelectionStart != Editor->SelectionStart || DiagnosticSelectionEnd != Editor->SelectionEnd))
            bHeatSampleDiagnosticsPending = true;
        const FVector2D Size = Geometry.GetLocalSize();
        const FSlateRect Bounds = Geometry.GetRenderBoundingRect();
        const bool bHasSize = Size.X > 0 && Size.Y > 0;
        FVector2D AreaMin, AreaMax;
        const FVector2D HeatStart = Editor->bNewArea ? Editor->OriginalArea.Min : Editor->SelectionStart;
        const FVector2D HeatEnd = Editor->bNewArea ? Editor->OriginalArea.Max : Editor->SelectionEnd;
        if (Editor->bHeatmapWholeMap) { AreaMin = FVector2D::ZeroVector; AreaMax = Size; }
        else ::Bounds(ToLocal(HeatStart, Size), ToLocal(HeatEnd, Size), AreaMin, AreaMax);
        const FVector2D AbsoluteMin = Geometry.LocalToAbsolute(AreaMin);
        const FVector2D AbsoluteMax = Geometry.LocalToAbsolute(AreaMax);
        const FSlateRect AreaClip(FMath::Min(AbsoluteMin.X, AbsoluteMax.X), FMath::Min(AbsoluteMin.Y, AbsoluteMax.Y),
            FMath::Max(AbsoluteMin.X, AbsoluteMax.X), FMath::Max(AbsoluteMin.Y, AbsoluteMax.Y));
        const double Left = FMath::Max(FMath::Max(Bounds.Left, CullingRect.Left), AreaClip.Left);
        const double Right = FMath::Min(FMath::Min(Bounds.Right, CullingRect.Right), AreaClip.Right);
        const double Top = FMath::Max(FMath::Max(Bounds.Top, CullingRect.Top), AreaClip.Top);
        const double Bottom = FMath::Min(FMath::Min(Bounds.Bottom, CullingRect.Bottom), AreaClip.Bottom);
        const bool bOverlaps = Right > Left && Bottom > Top;
        const int32 State = !bHasSize ? 0 : (bOverlaps ? 2 : 1);
        if (DiagnosticPaintState != State) bHeatSampleDiagnosticsPending = true;
        if (bHasSize && bOverlaps)
        {
            Elements.PushClip(FSlateClippingZone(AreaClip));
            FSlateDrawElement::MakeBox(Elements, Layer, Geometry.ToPaintGeometry(), &HeatBrush,
                ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, Editor->HeatmapOpacity));
            Elements.PopClip();
        }
        if (bHeatSampleDiagnosticsPending && LogGeograph.GetVerbosity() >= ELogVerbosity::Display)
        {
            UE_LOG(LogGeograph, Display, TEXT("Heat.Selection id=%s start=%s end=%s state=%d submitted=%d areaClip=(%.1f,%.1f,%.1f,%.1f) visible=(%.1f,%.1f,%.1f,%.1f)"), *Editor->OriginalArea.Id.ToString(), *HeatStart.ToString(), *HeatEnd.ToString(), State, bHasSize && bOverlaps, AreaClip.Left, AreaClip.Top, AreaClip.Right, AreaClip.Bottom, Left, Top, Right, Bottom);
            // Estimate the material's bounds and fog tests at 64 points in the visible clip.
            // This does not read GPU pixels or establish that the material actually rendered.
            UGeographTerrain* Terrain = UGeographTerrain::Get(this);
            if (bHasSize && bOverlaps && Terrain)
            {
                const FVector2D WestNorth(-324698.832031, -375000.0);
                constexpr double Span = 750000.0, Spacing = 800.0;
                int32 Outside = 0, FogRejected = 0, Passed = 0;
                UGeographTerrain::FFogDiagnostic FogDiagnostic;
                for (int32 Y = 0; Y < 8; ++Y)
                    for (int32 X = 0; X < 8; ++X)
                    {
                        const FVector2D Absolute(FMath::Lerp(Left, Right, (X + 0.5) / 8.0), FMath::Lerp(Top, Bottom, (Y + 0.5) / 8.0));
                        const FVector2D Local = Geometry.AbsoluteToLocal(Absolute);
                        const FVector2D UV(Local.X / Size.X, Local.Y / Size.Y);
                        if (UV.X < 0 || UV.Y < 0 || UV.X >= 1 || UV.Y >= 1) { ++Outside; continue; }
                        const FVector2D World = WestNorth + UV * Span;
                        const int32 GridX = FMath::FloorToInt(World.X / Spacing), GridY = FMath::FloorToInt(World.Y / Spacing);
                        const int32 CellX = GridX + 405, CellY = GridY + 468;
                        const FVector2D Center(GridX * Spacing, GridY * Spacing);
                        const FVector2D Lo = Center - FVector2D(Spacing, Spacing), Hi = Center + FVector2D(2 * Spacing, 2 * Spacing);
                        if (CellX < 0 || CellY < 0 || CellX + 1 >= 937 || CellY + 1 >= 937 || Lo.X < WestNorth.X || Lo.Y < WestNorth.Y || Hi.X >= WestNorth.X + Span || Hi.Y >= WestNorth.Y + Span) { ++Outside; continue; }
                        const FVector2D SampleMin(FMath::Min(Lo.X, World.X), FMath::Min(Lo.Y, World.Y));
                        const FVector2D SampleMax(FMath::Max(Hi.X, World.X), FMath::Max(Hi.Y, World.Y));
                        if (Terrain->IsRevealed(SampleMin, SampleMax, &FogDiagnostic)) ++Passed; else ++FogRejected;
                    }
                UE_LOG(LogGeograph, Display, TEXT("Heat.VisibleSamples count=64 outside=%d fogRejected=%d passed=%d (CPU estimate, not GPU pixels)"), Outside, FogRejected, Passed);
                UE_LOG(LogGeograph, Display, TEXT("Heat.FogDetail format=%d stride=%d bytes=%d checked=%d redPassOldMinFail=%d firstReason=%s pixel=(%d,%d) raw=(%d,%d,%d,%d) red=%d threshold=%d"), FogDiagnostic.Format, FogDiagnostic.Stride, FogDiagnostic.Bytes, FogDiagnostic.Checked, FogDiagnostic.RedPassOldMinFail, FogDiagnostic.Reason, FogDiagnostic.RejectedX, FogDiagnostic.RejectedY, FogDiagnostic.Channels[0], FogDiagnostic.Channels[1], FogDiagnostic.Channels[2], FogDiagnostic.Channels[3], FogDiagnostic.Red, FogDiagnostic.Threshold);
            }
            else UE_LOG(LogGeograph, Display, TEXT("Heat.VisibleSamples unavailable reason=%s"), !bHasSize ? TEXT("zero size") : !bOverlaps ? TEXT("no viewport overlap") : TEXT("terrain unavailable"));
            bHeatSampleDiagnosticsPending = false;
            bHasDiagnosticSelection = true;
            DiagnosticSelectionId = Editor->OriginalArea.Id;
            DiagnosticSelectionStart = Editor->SelectionStart;
            DiagnosticSelectionEnd = Editor->SelectionEnd;
        }
        if (DiagnosticPaintState != State)
        {
            DiagnosticPaintState = State;
            UE_LOG(LogGeograph, Display, TEXT("Heat.Paint state=%d submitted=%d size=%s scale=%.3f layer=%d bounds=(%.1f,%.1f,%.1f,%.1f) clip=(%.1f,%.1f,%.1f,%.1f) opacity=%.3f"), State, bHasSize && bOverlaps, *Size.ToString(), Geometry.GetAccumulatedLayoutTransform().GetScale(), Layer, Bounds.Left, Bounds.Top, Bounds.Right, Bounds.Bottom, CullingRect.Left, CullingRect.Top, CullingRect.Right, CullingRect.Bottom, Editor->HeatmapOpacity);
        }
    }
    else if (!Editor || !Editor->bHasSelection || !Editor->OriginalArea.Id.IsValid())
    {
        bHasDiagnosticSelection = false;
        if (Editor && Editor->bHeatmap && bHeatReady && DiagnosticPaintState != 3)
        {
            DiagnosticPaintState = 3;
            UE_LOG(LogGeograph, Display, TEXT("Heat.Paint skipped selection=%d validId=%d"), Editor->bHasSelection, Editor->OriginalArea.Id.IsValid());
        }
    }
    return Layer;
}

int32 UGeographMap::NativePaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect,
    FSlateWindowElementList& Elements, int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const
{
    int32 Layer = Super::NativePaint(Args, Geometry, CullingRect, Elements, LayerId, Style, bParentEnabled) + 1;
    const FVector2D Size = Geometry.GetLocalSize();
    if (Size.X <= 0 || Size.Y <= 0) return Layer;
    if (bNeedInitialPointerPath)
    {
        bNeedInitialPointerPath = false;
        const_cast<UGeographMap*>(this)->UpdatePointerPosition(PointerPosition);
        const_cast<UGeographMap*>(this)->SchedulePointerRefresh();
    }
    if (const AGeographAreas* Areas = AGeographAreas::Get(this))
    {
        for (const FGeographArea& Area : Areas->GetAreas())
        {
            const FVector2D A = ToLocal(Area.Min, Size), B = ToLocal(Area.Max, Size);
            Outline(Elements, Layer, Geometry, A, B, Area.BorderColor, Area.Id == HoverId || Area.Id == OriginalArea.Id ? 4.0f : 2.0f);
            const FVector2D PointerLocal = Geometry.AbsoluteToLocal(PointerPosition);
            FVector2D Min, Max;
            Bounds(A, B, Min, Max);
            if (!bPointerOnMap || !CullingRect.ContainsPoint(PointerPosition) || PointerLocal.X < Min.X || PointerLocal.X > Max.X ||
                PointerLocal.Y < Min.Y || PointerLocal.Y > Max.Y) continue;
            const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", 14);
            const FVector2D TextSize = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Area.Name, Font);
            const FVector2D Center = Geometry.LocalToAbsolute((Min + Max) * 0.5);
            UTexture2D* Icon = GeographResolveIcon(this, Area.IconID);
            const float IconWidth = Icon ? 15.f : 0.f;
            const FVector2D Label = Center - FVector2D((TextSize.X + IconWidth) * 0.5, TextSize.Y * 0.5);
            if (Icon)
            {
                TSharedPtr<FSlateBrush>& Brush = IconBrushes.FindOrAdd(Area.IconID);
                if (!Brush.IsValid()) Brush = MakeShared<FSlateBrush>();
                Brush->SetResourceObject(Icon);
                Brush->DrawAs = ESlateBrushDrawType::Image;
                Brush->ImageSize = FVector2D(12, 12);
                FSlateDrawElement::MakeBox(Elements, Layer + 1,
                    FPaintGeometry(FVector2D(Label.X, Center.Y - 6.f), FVector2D(12, 12), 1.f), Brush.Get());
            }
            FSlateFontInfo OutlinedFont = Font;
            OutlinedFont.OutlineSettings.OutlineSize = 1;
            OutlinedFont.OutlineSettings.OutlineColor = FLinearColor::Black;
            FSlateDrawElement::MakeText(Elements, Layer + 1, FPaintGeometry(Label + FVector2D(IconWidth, 0), TextSize, 1.f),
                Area.Name, OutlinedFont, ESlateDrawEffect::None, FLinearColor::White);
        }
    }
    if (bHasSelection)
    {
        FVector2D Min, Max;
        Bounds(ToLocal(SelectionStart, Size), ToLocal(SelectionEnd, Size), Min, Max);
        Outline(Elements, Layer + 2, Geometry, Min, Max, bNewArea ? FLinearColor::Yellow : OriginalArea.BorderColor, 3.0f);
    }
    return Layer + 3;
}
