#include "GeographWorld.h"
#include "GeographLog.h"
#include "GeographIconPicker.h"

#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "FGIconDatabaseSubsystem.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "ProceduralMeshComponent.h"
#include "UObject/ConstructorHelpers.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
    constexpr float Spacing = 500.f;
    constexpr float FadeEnd = 20000.f;
    constexpr float RibbonHeight = 180.f;
    constexpr int32 MaxPointsPerArea = 2048;
    constexpr int32 TraceBudget = 32;

}

AGeographWorld::AGeographWorld()
{
    PrimaryActorTick.bCanEverTick = true;
    Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("BorderMesh"));
    RootComponent = Mesh;
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    static ConstructorHelpers::FObjectFinder<UMaterialInterface> Material(TEXT("/Geograph/M_GeographBorder.M_GeographBorder"));
    if (Material.Succeeded()) Mesh->SetMaterial(0, Material.Object);
    else UE_LOG(LogGeograph, Warning, TEXT("World.Material unavailable path=/Geograph/M_GeographBorder.M_GeographBorder"));
}

void GeographInstallWorld(APlayerController* Controller)
{
    if (!IsValid(Controller) || !Controller->IsLocalController() || !Controller->GetWorld()) { UE_LOG(LogGeograph, Warning, TEXT("World.Install invalid controller, locality, or world")); return; }
    UWorld* World = Controller->GetWorld();
    for (TActorIterator<AGeographWorld> It(World); It; ++It)
        if (It->GetOwner() == Controller) return;
    FActorSpawnParameters Params;
    Params.Owner = Controller;
    Params.ObjectFlags |= RF_Transient;
    UE_LOG(LogGeograph, Display, TEXT("World.Install netMode=%d"), static_cast<int32>(World->GetNetMode()));
    if (AGeographWorld* Actor = World->SpawnActor<AGeographWorld>(AGeographWorld::StaticClass(), FTransform::Identity, Params))
        Actor->Initialize(Controller);
    else UE_LOG(LogGeograph, Warning, TEXT("World.Install spawn failed"));
}

void AGeographWorld::Initialize(APlayerController* InController)
{
    Controller = InController;
    UE_LOG(LogGeograph, Display, TEXT("World.Spawned material=%s registered=%d visible=%d"), *GetPathNameSafe(Mesh->GetMaterial(0)), Mesh->IsRegistered(), Mesh->IsVisible());
}

void AGeographWorld::BindStore()
{
    AGeographAreas* Found = AGeographAreas::Get(this);
    if (!Found && !bReportedMissingStore) { bReportedMissingStore = true; UE_LOG(LogGeograph, Warning, TEXT("World.Store unavailable")); }
    if (Found && bReportedMissingStore) { bReportedMissingStore = false; UE_LOG(LogGeograph, Display, TEXT("World.Store available")); }
    if (Store == Found) return;
    if (IsValid(Store)) Store->OnAreasChanged.Remove(ChangedHandle);
    Store = Found;
    UE_LOG(LogGeograph, Display, TEXT("World.Store bound=%d"), IsValid(Store));
    if (Store) ChangedHandle = Store->OnAreasChanged.AddUObject(this, &AGeographWorld::RebuildBorders);
    RebuildBorders();
}

void AGeographWorld::RebuildBorders()
{
    if (bDiagnosticSample)
    {
        LogTraceSummary(TEXT("border_rebuilt"));
        DiagnosticHits = DiagnosticMisses = DiagnosticInvalidHits = 0;
    }
    DiagnosticObservedTraceKinds = 0;
    DiagnosticTraceState = -1;
    DiagnosticMeshState = -1;
    TArray<FBorder> Previous = MoveTemp(Borders);
    TArray<FBorder> PreviousOrder = Previous;
    bool bTopologyChanged = false;
    if (IsValid(Store)) for (const FGeographArea& Area : Store->GetAreas())
    {
        const FVector2D Min(FMath::Min(Area.Min.X, Area.Max.X), FMath::Min(Area.Min.Y, Area.Max.Y));
        const FVector2D Max(FMath::Max(Area.Min.X, Area.Max.X), FMath::Max(Area.Min.Y, Area.Max.Y));
        if (Max.X <= Min.X || Max.Y <= Min.Y) continue;
        const int32 Existing = Previous.IndexOfByPredicate([&](const FBorder& Border) { return Border.Id == Area.Id && Border.Min == Min && Border.Max == Max; });
        if (Existing != INDEX_NONE)
        {
            Borders.Add(MoveTemp(Previous[Existing]));
            if (Borders.Last().Color != Area.BorderColor) { Borders.Last().Color = Area.BorderColor; bMeshDirty = true; }
            Previous.RemoveAtSwap(Existing);
            continue;
        }
        bTopologyChanged = true;
        FBorder& Border = Borders.AddDefaulted_GetRef();
        Border.Id = Area.Id;
        Border.Min = Min;
        Border.Max = Max;
        Border.Color = Area.BorderColor;
        const FVector Corners[] = { FVector(Min.X, Min.Y, 0), FVector(Max.X, Min.Y, 0), FVector(Max.X, Max.Y, 0), FVector(Min.X, Max.Y, 0) };
        const float Step = FMath::Max(Spacing, static_cast<float>((Max.X - Min.X + Max.Y - Min.Y) * 2.0 / (MaxPointsPerArea - 4)));
        for (int32 Edge = 0; Edge < 4; ++Edge)
        {
            const FVector& Start = Corners[Edge];
            const FVector& End = Corners[(Edge + 1) % 4];
            const int32 Count = FMath::Max(1, FMath::CeilToInt(FVector::Distance(Start, End) / Step));
            for (int32 I = 0; I < Count; ++I)
                Border.Points.Add({FMath::Lerp(Start, End, static_cast<float>(I) / Count), false, true});
        }
    }
    bMeshDirty |= bTopologyChanged || !Previous.IsEmpty();
    UE_LOG(LogGeograph, Display, TEXT("World.Rebuild areas=%d borders=%d topologyChanged=%d removed=%d"), IsValid(Store) ? Store->GetAreas().Num() : 0, Borders.Num(), bTopologyChanged, Previous.Num());
    for (int32 Index = 0; Index < FMath::Min(Borders.Num(), 3); ++Index)
    {
        const FBorder& Border = Borders[Index];
        UE_LOG(LogGeograph, Display, TEXT("World.Border id=%s min=%s max=%s points=%d"), *Border.Id.ToString(), *Border.Min.ToString(), *Border.Max.ToString(), Border.Points.Num());
    }
    bool bLocalIndicesChanged = bTopologyChanged || !Previous.IsEmpty() || Borders.Num() != PreviousOrder.Num();
    for (int32 Index = 0; !bLocalIndicesChanged && Index < Borders.Num(); ++Index)
    {
        bLocalIndicesChanged = Borders[Index].Id != PreviousOrder[Index].Id ||
            Borders[Index].Min != PreviousOrder[Index].Min || Borders[Index].Max != PreviousOrder[Index].Max;
    }
    if (bLocalIndicesChanged)
    {
        LocalPoints.Empty();
        bLocalQueueDirty = true;
    }
    UpdateLabel();
}

void AGeographWorld::InvalidateSurface(const FBox& WorldBounds)
{
    if (!WorldBounds.IsValid) return;
    bool bPointsDirtied = false;
    for (FBorder& Border : Borders)
        for (FPoint& Point : Border.Points)
            if (Point.Position.X >= WorldBounds.Min.X && Point.Position.X <= WorldBounds.Max.X &&
                Point.Position.Y >= WorldBounds.Min.Y && Point.Position.Y <= WorldBounds.Max.Y)
            {
                bPointsDirtied = true;
                bMeshDirty |= Point.bValid;
                Point.bValid = false;
                Point.bDirty = true;
            }
    if (bPointsDirtied) bLocalQueueDirty = true;
}

void AGeographWorld::UpdateLocalPoints(const FVector& Camera)
{
    if (bDiagnosticSample) LogTraceSummary(TEXT("queue_replaced"));
    DiagnosticHits = DiagnosticMisses = DiagnosticInvalidHits = 0;
    bDiagnosticSample = false;
    LocalPoints.Empty();
    LocalCamera = Camera;
    const float Radius = FadeEnd + Spacing * 3.f;
    for (int32 B = 0; B < Borders.Num(); ++B)
    {
        const FBorder& Border = Borders[B];
        for (int32 I = 0; I < Border.Points.Num(); ++I)
            if (Border.Points[I].bDirty && FVector2D::Distance(FVector2D(Border.Points[I].Position), FVector2D(Camera)) <= Radius)
                LocalPoints.Add({B, I});
    }
    const int32 QueueState = LocalPoints.IsEmpty() ? 0 : 1;
    if (DiagnosticQueueState != QueueState)
    {
        DiagnosticQueueState = QueueState;
        UE_LOG(LogGeograph, Display, TEXT("World.Queue dirtyLocal=%d borders=%d camera=%s radius=%.0f fadeEnd=%.0f"), LocalPoints.Num(), Borders.Num(), *Camera.ToString(), Radius, FadeEnd);
    }
    LocalPoints.Sort([&](const FLocalPoint& A, const FLocalPoint& B)
    {
        return FVector2D::DistSquared(FVector2D(Borders[A.BorderIndex].Points[A.PointIndex].Position), FVector2D(Camera)) >
            FVector2D::DistSquared(FVector2D(Borders[B.BorderIndex].Points[B.PointIndex].Position), FVector2D(Camera));
    });
}

void AGeographWorld::UpdateSamples()
{
    const int32 Count = FMath::Min(TraceBudget, LocalPoints.Num());
    for (int32 Visited = 0; Visited < Count; ++Visited)
    {
        const FLocalPoint Local = LocalPoints.Pop();
        FPoint* Point = &Borders[Local.BorderIndex].Points[Local.PointIndex];
        if (!Point->bDirty) continue;
        FHitResult Hit;
        FCollisionQueryParams Params(SCENE_QUERY_STAT(GeographBorder), false, Controller ? Controller->GetPawn() : nullptr);
        Params.AddIgnoredActor(this);
        const FVector Start(Point->Position.X, Point->Position.Y, 500000.f);
        const FVector End(Point->Position.X, Point->Position.Y, -500000.f);
        const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Start, End, ECC_Visibility, Params);
        Point->bValid = bHit &&
            FMath::IsFinite(Hit.ImpactPoint.Z) && Hit.ImpactPoint.Z >= End.Z && Hit.ImpactPoint.Z <= Start.Z;
        if (Point->bValid) ++DiagnosticHits;
        else if (bHit) ++DiagnosticInvalidHits;
        else ++DiagnosticMisses;
        const int32 TraceKind = Point->bValid ? 1 : (bHit ? 4 : 2);
        if (!(DiagnosticObservedTraceKinds & TraceKind))
        {
            DiagnosticObservedTraceKinds |= TraceKind;
            UE_LOG(LogGeograph, Display, TEXT("World.TraceProgress kind=%d hit=%d miss=%d invalidHit=%d remaining=%d position=%s impact=%s actor=%s"), TraceKind, DiagnosticHits, DiagnosticMisses, DiagnosticInvalidHits, LocalPoints.Num(), *Point->Position.ToString(), *Hit.ImpactPoint.ToString(), *GetNameSafe(Hit.GetActor()));
        }
        if (!bDiagnosticSample)
        {
            bDiagnosticSample = true;
            DiagnosticTracePosition = Point->Position;
            DiagnosticTraceImpact = Hit.ImpactPoint;
            DiagnosticTraceActor = GetNameSafe(Hit.GetActor());
        }
        Point->bDirty = false;
        if (Point->bValid) Point->Position.Z = Hit.ImpactPoint.Z + 8.f;
        bMeshDirty |= Point->bValid;
    }
    if (LocalPoints.IsEmpty() && bDiagnosticSample) LogTraceSummary(TEXT("drained"));
}

void AGeographWorld::LogTraceSummary(const TCHAR* Reason)
{
    if (bDiagnosticSample)
    {
        const int32 Total = DiagnosticHits + DiagnosticMisses + DiagnosticInvalidHits;
        const int32 Failures = DiagnosticMisses + DiagnosticInvalidHits;
        const int32 FailureBand = Failures == 0 ? 0 : (Failures * 4 < Total ? 1 : (Failures * 4 <= Total * 3 ? 2 : 3));
        const int32 State = (DiagnosticHits ? 1 : 0) | (DiagnosticMisses ? 2 : 0) | (DiagnosticInvalidHits ? 4 : 0) | (FailureBand << 3);
        if (DiagnosticTraceState != State)
        {
            DiagnosticTraceState = State;
            UE_LOG(LogGeograph, Display, TEXT("World.TraceSummary reason=%s hit=%d miss=%d invalidHit=%d failureBand=%d remaining=%d meshDirty=%d hasMesh=%d sections=%d example=%s impact=%s actor=%s camera=%s fadeEnd=%.0f"), Reason, DiagnosticHits, DiagnosticMisses, DiagnosticInvalidHits, FailureBand, LocalPoints.Num(), bMeshDirty, bHasMesh, Mesh->GetNumSections(), *DiagnosticTracePosition.ToString(), *DiagnosticTraceImpact.ToString(), *DiagnosticTraceActor, *LocalCamera.ToString(), FadeEnd);
        }
        bDiagnosticSample = false;
    }
}

void AGeographWorld::UpdateMesh()
{
    TArray<FVector> Vertices, Normals;
    TArray<int32> Triangles;
    TArray<FVector2D> UVs;
    TArray<FLinearColor> Colors;
    TArray<FProcMeshTangent> Tangents;
    int32 InvalidSegments = 0, UntracedSegments = 0, SteepSegments = 0, DirtyPoints = 0, ValidPoints = 0;
    for (const FBorder& Border : Borders)
    {
        // Fit a whole number of flame periods around the closed perimeter so
        // the animated silhouette joins continuously at the first point.
        float PerimeterMetres = 0.f;
        for (const FPoint& Point : Border.Points) { DirtyPoints += Point.bDirty; ValidPoints += Point.bValid; }
        for (int32 I = 0; I < Border.Points.Num(); ++I)
            PerimeterMetres += FVector2D::Distance(FVector2D(Border.Points[I].Position), FVector2D(Border.Points[(I + 1) % Border.Points.Num()].Position)) / 100.f;
        if (PerimeterMetres <= 0.f) continue;
        const float Period = 2.f * PI / 0.9f;
        const float UVScale = FMath::Max(1.f, FMath::RoundToFloat(PerimeterMetres / Period)) * Period / PerimeterMetres;
        float DistanceMetres = 0.f;
        for (int32 I = 0; I < Border.Points.Num(); ++I)
        {
            const FPoint& P = Border.Points[I];
            const FPoint& Q = Border.Points[(I + 1) % Border.Points.Num()];
            const float NextDistance = DistanceMetres + FVector2D::Distance(FVector2D(P.Position), FVector2D(Q.Position)) / 100.f;
            const float StartDistance = DistanceMetres;
            DistanceMetres = NextDistance;
            if (!P.bValid || !Q.bValid)
            {
                if ((!P.bValid && P.bDirty) || (!Q.bValid && Q.bDirty)) ++UntracedSegments;
                else ++InvalidSegments;
                continue;
            }
            if (FMath::Abs(P.Position.Z - Q.Position.Z) > FMath::Max(250.0, FVector2D::Distance(FVector2D(P.Position), FVector2D(Q.Position)) * 1.5)) { ++SteepSegments; continue; }
            const int32 Base = Vertices.Num();
            const FVector Up(0, 0, RibbonHeight);
            Vertices.Append({P.Position, Q.Position, Q.Position + Up, P.Position + Up});
            Triangles.Append({Base, Base + 1, Base + 2, Base, Base + 2, Base + 3});
            UVs.Append({FVector2D(StartDistance * UVScale, 0), FVector2D(NextDistance * UVScale, 0), FVector2D(NextDistance * UVScale, 1), FVector2D(StartDistance * UVScale, 1)});
            Colors.Append({Border.Color, Border.Color, Border.Color, Border.Color});
        }
    }
    const int32 ValidSegmentCount = Vertices.Num() / 4 + SteepSegments;
    const int32 SampledSegmentCount = ValidSegmentCount + InvalidSegments;
    const auto SeverityBand = [](int32 Count, int32 Total) { return Count == 0 || Total == 0 ? 0 : (Count * 4 < Total ? 1 : (Count * 4 <= Total * 3 ? 2 : 3)); };
    const int32 InvalidBand = SeverityBand(InvalidSegments, SampledSegmentCount), SteepBand = SeverityBand(SteepSegments, ValidSegmentCount);
    const int32 State = (Vertices.IsEmpty() ? 0 : 1) | (InvalidBand << 1) | (SteepBand << 3);
    const bool bLogMeshState = DiagnosticMeshState != State;
    if (bLogMeshState)
    {
        DiagnosticMeshState = State;
        UE_LOG(LogGeograph, Display, TEXT("World.Mesh state=%d vertices=%d triangles=%d validPoints=%d dirtyPoints=%d untracedSegments=%d invalidSegments=%d invalidBand=%d steepSegments=%d steepBand=%d registered=%d visible=%d"), State, Vertices.Num(), Triangles.Num() / 3, ValidPoints, DirtyPoints, UntracedSegments, InvalidSegments, InvalidBand, SteepSegments, SteepBand, Mesh->IsRegistered(), Mesh->IsVisible());
    }
    if (Vertices.IsEmpty()) { if (bHasMesh) Mesh->ClearAllMeshSections(); bHasMesh = false; return; }
    Mesh->CreateMeshSection_LinearColor(0, Vertices, Triangles, Normals, UVs, Colors, Tangents, false);
    if (bLogMeshState)
    {
        UMaterialInterface* Material = Mesh->GetMaterial(0);
        const UMaterial* BaseMaterial = Material ? Material->GetMaterial() : nullptr;
        UE_LOG(LogGeograph, Display, TEXT("World.MeshSubmitted material=%s base=%s domain=%d registered=%d visible=%d boundsOrigin=%s boundsExtent=%s"), *GetPathNameSafe(Material), *GetPathNameSafe(BaseMaterial), BaseMaterial ? static_cast<int32>(BaseMaterial->MaterialDomain) : -1, Mesh->IsRegistered(), Mesh->IsVisible(), *Mesh->Bounds.Origin.ToString(), *Mesh->Bounds.BoxExtent.ToString());
    }
    bHasMesh = true;
}

void AGeographWorld::UpdateLabel()
{
    const FGeographArea* Inside = nullptr;
    if (IsValid(Controller) && IsValid(Controller->GetPawn()) && IsValid(Store))
    {
        const FVector Location = Controller->GetPawn()->GetActorLocation();
        for (const FGeographArea& Area : Store->GetAreas())
            if (Location.X >= FMath::Min(Area.Min.X, Area.Max.X) && Location.X <= FMath::Max(Area.Min.X, Area.Max.X) && Location.Y >= FMath::Min(Area.Min.Y, Area.Max.Y) && Location.Y <= FMath::Max(Area.Min.Y, Area.Max.Y)) { Inside = &Area; break; }
    }
    if (Inside && LabelText)
    {
        LabelText->SetText(FText::FromString(Inside->Name));
        FLinearColor LabelColor = Inside->BorderColor;
        LabelColor.A = 1.f;
        LabelText->SetColorAndOpacity(LabelColor);
    }
    const int32 IconID = Inside ? Inside->IconID : INDEX_NONE;
    if (LabelIcon && (IconID != LabelIconID || !bLabelIconResolved))
    {
        LabelIconID = IconID;
        AFGIconDatabaseSubsystem* Database = IconID == INDEX_NONE ? nullptr : AFGIconDatabaseSubsystem::Get(this);
        bLabelIconResolved = IconID == INDEX_NONE || (IsValid(Database) && Database->IsInitialized());
        LabelIconTexture = bLabelIconResolved ? GeographResolveIcon(this, IconID) : nullptr;
        LabelIconBrush.SetResourceObject(LabelIconTexture);
        LabelIcon->SetVisibility(LabelIconTexture ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
    }
    if (LabelWidget) LabelWidget->SetVisibility(Inside ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
}

void AGeographWorld::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!IsValid(Controller)) { Destroy(); return; }
    BindStore();
    if (!LabelWidget && GetWorld()->GetGameViewport())
    {
        SAssignNew(LabelWidget, SBox)
        [ SNew(SConstraintCanvas)
            + SConstraintCanvas::Slot().Anchors(FAnchors(.22f, 0.f)).Alignment(FVector2D(1.f, 0.f)).Offset(FMargin(0, 25, 0, 0)).AutoSize(true)
        [ SNew(SBorder).Padding(FMargin(12, 5)).BorderBackgroundColor(FLinearColor(0, .08f, .1f, .65f))
            [ SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
                [ SAssignNew(LabelIcon, SImage).Image(&LabelIconBrush).Visibility(EVisibility::Collapsed) ]
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                [ SAssignNew(LabelText, STextBlock) ]
            ] ] ];
        LabelIconBrush.DrawAs = ESlateBrushDrawType::Image;
        LabelIconBrush.ImageSize = FVector2D(20, 20);
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(LabelWidget.ToSharedRef());
        LabelWidget->SetVisibility(EVisibility::Collapsed);
    }
    UpdateLabel();
    FVector Camera; FRotator Rotation;
    Controller->GetPlayerViewPoint(Camera, Rotation);
    if (bLocalQueueDirty || FVector2D::Distance(FVector2D(Camera), FVector2D(LocalCamera)) > Spacing)
    {
        UpdateLocalPoints(Camera);
        bLocalQueueDirty = false;
    }
    RefreshRemaining -= DeltaSeconds;
    if (RefreshRemaining <= 0.f && LocalPoints.Num() > 0) { UpdateSamples(); RefreshRemaining = .1f; }
    if (bMeshDirty) { UpdateMesh(); bMeshDirty = false; }
}

void AGeographWorld::EndPlay(const EEndPlayReason::Type Reason)
{
    UE_LOG(LogGeograph, Display, TEXT("World.EndPlay reason=%d borders=%d hasMesh=%d"), static_cast<int32>(Reason), Borders.Num(), bHasMesh);
    if (IsValid(Store)) Store->OnAreasChanged.Remove(ChangedHandle);
    if (LabelWidget && GetWorld() && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(LabelWidget.ToSharedRef());
    Super::EndPlay(Reason);
}
