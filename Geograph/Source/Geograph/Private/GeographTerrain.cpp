#include "GeographTerrain.h"
#include "GeographLog.h"

#include "Buildables/FGBuildable.h"
#include "CoreGlobals.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FGMapManager.h"
#include "FGMapCompassSettings.h"
#include "HAL/PlatformTime.h"
#include "Math/Float16.h"
#include "TextureResource.h"
#include "Async/Async.h"
#include "Misc/Compression.h"
#include "Misc/Crc.h"

#include "GeographTerrainHeatData.inl"

namespace Geograph::Terrain
{
constexpr double TerrainWest = -324698.832031;
constexpr double TerrainNorth = -375000.0;
constexpr double MapSpan = 750000.0;
constexpr double GridSpacing = 800.0;
constexpr int32 FogSize = 512;
constexpr int32 TerrainTraceBudget = 64;
constexpr int32 HeatX0 = -405, HeatX1 = 531, HeatY0 = -468, HeatY1 = 468;
constexpr int32 HeatWidth = HeatX1 - HeatX0 + 1, HeatHeight = HeatY1 - HeatY0 + 1;
}

using namespace Geograph::Terrain;

bool UGeographTerrain::CaptureFog(FVector2D Min, FVector2D Max, TArray<uint8>& Snapshot)
{
    Snapshot.Reset();
    if (!FMath::IsFinite(Min.X) || !FMath::IsFinite(Min.Y) || !FMath::IsFinite(Max.X) || !FMath::IsFinite(Max.Y) ||
        Min.X > Max.X || Min.Y > Max.Y || Min.X < TerrainWest || Min.Y < TerrainNorth ||
        Max.X >= TerrainWest + MapSpan || Max.Y >= TerrainNorth + MapSpan) return false;
    AFGMapManager* Manager = AFGMapManager::Get(GetWorld());
    const UTexture2D* Texture = Manager ? Manager->GetFogOfWarTexture() : nullptr;
    if (!Texture || Texture->GetSizeX() != FogSize || Texture->GetSizeY() != FogSize) return false;
    const TArray<uint8>& Data = Manager->GetFogOfWarRawData();
    int32 Stride = 0;
    if (Data.Num() == FogSize * FogSize && Texture->GetPixelFormat() == PF_G8) Stride = 1;
    else if (Data.Num() == FogSize * FogSize * 4 &&
        (Texture->GetPixelFormat() == PF_B8G8R8A8 || Texture->GetPixelFormat() == PF_R8G8B8A8)) Stride = 4;
    else return false;

    // Include rounded sample centers and their slope neighbors, plus fog filtering.
    const double Margin = GridSpacing * 1.5;
    const int32 X0 = FMath::FloorToInt((FMath::Clamp(Min.X - Margin, TerrainWest, TerrainWest + MapSpan) - TerrainWest) / MapSpan * FogSize - 0.5);
    const int32 X1 = FMath::FloorToInt((FMath::Clamp(Max.X + Margin, TerrainWest, TerrainWest + MapSpan) - TerrainWest) / MapSpan * FogSize - 0.5) + 1;
    const int32 Y0 = FMath::FloorToInt((FMath::Clamp(Min.Y - Margin, TerrainNorth, TerrainNorth + MapSpan) - TerrainNorth) / MapSpan * FogSize - 0.5);
    const int32 Y1 = FMath::FloorToInt((FMath::Clamp(Max.Y + Margin, TerrainNorth, TerrainNorth + MapSpan) - TerrainNorth) / MapSpan * FogSize - 0.5) + 1;
    for (int32 Y = Y0; Y <= Y1; ++Y)
        for (int32 X = X0; X <= X1; ++X)
            for (int32 AddressY = 0; AddressY < (Y < 0 || Y >= FogSize ? 2 : 1); ++AddressY)
                for (int32 AddressX = 0; AddressX < (X < 0 || X >= FogSize ? 2 : 1); ++AddressX)
                {
                    const int32 PX = AddressX ? (X + FogSize) % FogSize : FMath::Clamp(X, 0, FogSize - 1);
                    const int32 PY = AddressY ? (Y + FogSize) % FogSize : FMath::Clamp(Y, 0, FogSize - 1);
                    const int32 Index = PY * FogSize + PX;
                    const int32 RedOffset = Texture->GetPixelFormat() == PF_B8G8R8A8 ? 2 : 0;
                    Snapshot.Add(Data[Index * Stride + RedOffset]);
                }
    return true;
}

UGeographTerrain* UGeographTerrain::Get(const UObject* Context)
{
    UWorld* World = Context ? Context->GetWorld() : nullptr;
    return World ? World->GetSubsystem<UGeographTerrain>() : nullptr;
}

bool UGeographTerrain::IsRevealed(FVector2D Min, FVector2D Max, FFogDiagnostic* Diagnostic)
{
    if (!FMath::IsFinite(Min.X) || !FMath::IsFinite(Min.Y) || !FMath::IsFinite(Max.X) || !FMath::IsFinite(Max.Y) ||
        Min.X > Max.X || Min.Y > Max.Y || Min.X < TerrainWest || Min.Y < TerrainNorth ||
        Max.X >= TerrainWest + MapSpan || Max.Y >= TerrainNorth + MapSpan) { if (Diagnostic && FCString::Strcmp(Diagnostic->Reason, TEXT("none")) == 0) Diagnostic->Reason = TEXT("bounds"); return false; }
    AFGMapManager* Manager = AFGMapManager::Get(GetWorld());
    const UTexture2D* Texture = Manager ? Manager->GetFogOfWarTexture() : nullptr;
    if (!Texture || Texture->GetSizeX() != FogSize || Texture->GetSizeY() != FogSize) { if (Diagnostic && FCString::Strcmp(Diagnostic->Reason, TEXT("none")) == 0) Diagnostic->Reason = TEXT("texture unavailable or wrong size"); return false; }
    const TArray<uint8>& Data = Manager->GetFogOfWarRawData();
    if (Diagnostic) { Diagnostic->Format = static_cast<int32>(Texture->GetPixelFormat()); Diagnostic->Bytes = Data.Num(); }
    int32 Stride = 0;
    if (Data.Num() == FogSize * FogSize && Texture->GetPixelFormat() == PF_G8) Stride = 1;
    else if (Data.Num() == FogSize * FogSize * 4 &&
        (Texture->GetPixelFormat() == PF_B8G8R8A8 || Texture->GetPixelFormat() == PF_R8G8B8A8)) Stride = 4;
    else { if (Diagnostic && FCString::Strcmp(Diagnostic->Reason, TEXT("none")) == 0) Diagnostic->Reason = TEXT("unsupported format or byte count"); return false; }
    if (Diagnostic) Diagnostic->Stride = Stride;
    if (FogThresholds.Num() != FogSize * FogSize) LoadBakedHeights();
    const int32 X0 = FMath::FloorToInt((Min.X - TerrainWest) / MapSpan * FogSize - 0.5);
    const int32 X1 = FMath::FloorToInt((Max.X - TerrainWest) / MapSpan * FogSize - 0.5) + 1;
    const int32 Y0 = FMath::FloorToInt((Min.Y - TerrainNorth) / MapSpan * FogSize - 0.5);
    const int32 Y1 = FMath::FloorToInt((Max.Y - TerrainNorth) / MapSpan * FogSize - 0.5) + 1;
    for (int32 Y = Y0; Y <= Y1; ++Y)
        for (int32 X = X0; X <= X1; ++X)
            for (int32 AddressY = 0; AddressY < (Y < 0 || Y >= FogSize ? 2 : 1); ++AddressY)
                for (int32 AddressX = 0; AddressX < (X < 0 || X >= FogSize ? 2 : 1); ++AddressX)
                {
                    // Check both clamped and wrapped edge samples conservatively.
                    const int32 PX = AddressX ? (X + FogSize) % FogSize : FMath::Clamp(X, 0, FogSize - 1);
                    const int32 PY = AddressY ? (Y + FogSize) % FogSize : FMath::Clamp(Y, 0, FogSize - 1);
                    const int32 Index = PY * FogSize + PX;
                    const int32 RedOffset = Texture->GetPixelFormat() == PF_B8G8R8A8 ? 2 : 0;
                    const uint8 Depth = Data[Index * Stride + RedOffset];
                    const uint8 Threshold = FogThreshold(PX, PY);
                    if (Diagnostic)
                    {
                        ++Diagnostic->Checked;
                        if (Stride == 4 && Depth >= Threshold && FMath::Min(Data[Index * Stride], Data[Index * Stride + 2]) < Threshold) ++Diagnostic->RedPassOldMinFail;
                        if (Depth < Threshold && FCString::Strcmp(Diagnostic->Reason, TEXT("none")) == 0)
                        {
                            Diagnostic->Reason = TEXT("red below threshold");
                            Diagnostic->RejectedX = PX; Diagnostic->RejectedY = PY;
                            for (int32 Channel = 0; Channel < Stride; ++Channel) Diagnostic->Channels[Channel] = Data[Index * Stride + Channel];
                            Diagnostic->Red = Depth; Diagnostic->Threshold = Threshold;
                        }
                    }
                    if (Depth < Threshold) return false;
                }
    return true;
}

void UGeographTerrain::PrepareHeatmap()
{
    if (HeatFuture.IsValid())
    {
        if (!HeatFuture.IsReady()) return;
        TArray<uint8> Data = HeatFuture.Get();
        HeatFuture.Reset();
        UE_LOG(LogGeograph, Display, TEXT("Heat.AsyncComplete bytes=%d expected=%d"), Data.Num(), HeatWidth * HeatHeight + FogSize * FogSize);
        if (Data.Num() != HeatWidth * HeatHeight + FogSize * FogSize)
        {
            UE_LOG(LogGeograph, Warning, TEXT("Heat.OutputSize invalid bytes=%d expected=%d"), Data.Num(), HeatWidth * HeatHeight + FogSize * FogSize);
            return;
        }
        uint8 SlopeMin = 255, SlopeMax = 0, ThresholdMin = 255, ThresholdMax = 0;
        for (int32 Sample = 0; Sample < 16; ++Sample)
        {
            const uint8 Slope = Data[Sample * (HeatWidth * HeatHeight - 1) / 15];
            const uint8 Threshold = Data[HeatWidth * HeatHeight + Sample * (FogSize * FogSize - 1) / 15];
            SlopeMin = FMath::Min(SlopeMin, Slope); SlopeMax = FMath::Max(SlopeMax, Slope);
            ThresholdMin = FMath::Min(ThresholdMin, Threshold); ThresholdMax = FMath::Max(ThresholdMax, Threshold);
        }
        UE_LOG(LogGeograph, Display, TEXT("Heat.PayloadSamples count=16 slopeMin=%u slopeMax=%u thresholdMin=%u thresholdMax=%u"), static_cast<uint32>(SlopeMin), static_cast<uint32>(SlopeMax), static_cast<uint32>(ThresholdMin), static_cast<uint32>(ThresholdMax));
        auto MakeDataTexture = [](int32 SizeX, int32 SizeY, const uint8* Bytes) -> UTexture2D*
        {
            UTexture2D* Result = UTexture2D::CreateTransient(SizeX, SizeY, PF_G8);
            if (!Result || !Result->GetPlatformData() || Result->GetPlatformData()->Mips.IsEmpty()) return nullptr;
            Result->SRGB = false;
            Result->Filter = TF_Nearest;
            Result->AddressX = TA_Clamp;
            Result->AddressY = TA_Clamp;
            FTexture2DMipMap& Mip = Result->GetPlatformData()->Mips[0];
            void* Destination = Mip.BulkData.Lock(LOCK_READ_WRITE);
            if (!Destination) { Mip.BulkData.Unlock(); return nullptr; }
            FMemory::Memcpy(Destination, Bytes, SizeX * SizeY);
            Mip.BulkData.Unlock();
            Result->UpdateResource();
            return Result;
        };
        SlopeTexture = MakeDataTexture(HeatWidth, HeatHeight, Data.GetData());
        ThresholdTexture = MakeDataTexture(FogSize, FogSize, Data.GetData() + HeatWidth * HeatHeight);
        UE_LOG(LogGeograph, Display, TEXT("Heat.Textures slope=%d dimensions=%dx%d threshold=%d dimensions=%dx%d format=PF_G8"), IsValid(SlopeTexture), HeatWidth, HeatHeight, IsValid(ThresholdTexture), FogSize, FogSize);
        if (!SlopeTexture || !ThresholdTexture) UE_LOG(LogGeograph, Warning, TEXT("Heat.TextureCreate failed"));
        FogThresholds.Reset();
        FogThresholds.Append(Data.GetData() + HeatWidth * HeatHeight, FogSize * FogSize);
        FogThresholdValid.Init(1, FogSize * FogSize);
        return;
    }
    if (bTriedHeatmap) return;
    const UFGMapCompassSettings* Settings = UFGMapCompassSettings::Get();
    UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/Assets/MapTest/HeightData_Test.HeightData_Test"));
    if (!Settings || !Texture)
    {
        if (!bLoggedMissingHeatSource) { bLoggedMissingHeatSource = true; UE_LOG(LogGeograph, Warning, TEXT("Heat.Source missing settings=%d texture=%d"), IsValid(Settings), IsValid(Texture)); }
        return;
    }
    if (bLoggedMissingHeatSource) UE_LOG(LogGeograph, Display, TEXT("Heat.Source prerequisites recovered"));
    bTriedHeatmap = true;
    UE_LOG(LogGeograph, Display, TEXT("Heat.Source path=%s format=%d dimensions=%dx%d lowest=%.3f expectedLowest=-52520.949 highest=%.3f expectedHighest=47090.789"), *Texture->GetPathName(), static_cast<int32>(Texture->GetPixelFormat()), Texture->GetSizeX(), Texture->GetSizeY(), Settings->mLowestWorldLocation, Settings->mHighestWorldLocation);
    if (!FMath::IsNearlyEqual(Settings->mLowestWorldLocation, -52520.949219f, 0.1f) ||
        !FMath::IsNearlyEqual(Settings->mHighestWorldLocation, 47090.789062f, 0.1f) || Texture->GetPixelFormat() != PF_R16F)
    {
        UE_LOG(LogGeograph, Warning, TEXT("Heat.Source incompatible height settings or pixel format (%.3f, %.3f, %d) expected=(-52520.949, 47090.789, PF_R16F)"),
            Settings->mLowestWorldLocation, Settings->mHighestWorldLocation, static_cast<int32>(Texture->GetPixelFormat()));
        return;
    }
    FTexturePlatformData* Platform = Texture->GetPlatformData();
    if (!Platform || Platform->Mips.Num() == 0) { UE_LOG(LogGeograph, Warning, TEXT("Heat.Source has no platform mip")); return; }
    FTexture2DMipMap& Mip = Platform->Mips[0];
    UE_LOG(LogGeograph, Display, TEXT("Heat.SourceMip dimensions=%dx%d bytes=%lld expectedBytes=%d"), Mip.SizeX, Mip.SizeY, static_cast<long long>(Mip.BulkData.GetBulkDataSize()), 2048 * 2048 * 2);
    if (Mip.SizeX != 2048 || Mip.SizeY != 2048 || Mip.BulkData.GetBulkDataSize() != 2048 * 2048 * 2)
    {
        UE_LOG(LogGeograph, Warning, TEXT("Heat.Source incompatible mip (%d x %d, %lld bytes) expected=(2048 x 2048, 8388608 bytes)"), Mip.SizeX, Mip.SizeY, static_cast<long long>(Mip.BulkData.GetBulkDataSize()));
        return;
    }
    const void* Bytes = Mip.BulkData.LockReadOnly();
    if (!Bytes) { Mip.BulkData.Unlock(); UE_LOG(LogGeograph, Warning, TEXT("Heat.Source mip could not be read")); return; }
    TArray<uint8> Source;
    Source.SetNumUninitialized(2048 * 2048 * 2);
    FMemory::Memcpy(Source.GetData(), Bytes, Source.Num());
    Mip.BulkData.Unlock();
    UE_LOG(LogGeograph, Display, TEXT("Heat.AsyncStart sourceBytes=%d compressedBytes=%d expectedOutput=%d"), Source.Num(), static_cast<int32>(sizeof(HeatPayload)), HeatPayloadSize);
    HeatFuture = Async(EAsyncExecution::ThreadPool, [Source = MoveTemp(Source)]() -> TArray<uint8>
    {
        TArray<uint8> Result;
        const uint32 ActualCrc = FCrc::MemCrc32(Source.GetData(), Source.Num());
        UE_LOG(LogGeograph, Display, TEXT("Heat.SourceCRC actual=%08x expected=%08x"), ActualCrc, HeatSourceCrc);
        if (ActualCrc != HeatSourceCrc) { UE_LOG(LogGeograph, Warning, TEXT("Heat.SourceCRC mismatch")); return Result; }
        Result.SetNumUninitialized(HeatPayloadSize);
        if (!FCompression::UncompressMemory(NAME_Zlib, Result.GetData(), Result.Num(), HeatPayload, sizeof(HeatPayload))) { UE_LOG(LogGeograph, Warning, TEXT("Heat.Decompress failed")); Result.Reset(); }
        return Result;
    });
}

bool UGeographTerrain::LoadBakedHeights()
{
    if (bTriedBakedHeights) return BakedSize > 0;
    bTriedBakedHeights = true;
    UTexture2D* Texture = LoadObject<UTexture2D>(nullptr, TEXT("/Game/FactoryGame/Interface/UI/Assets/MapTest/HeightData_Test.HeightData_Test"));
    const UFGMapCompassSettings* Settings = UFGMapCompassSettings::Get();
    if (!Texture || !Settings || Texture->GetPixelFormat() != PF_R16F ||
        !FMath::IsFinite(Settings->mLowestWorldLocation) || !FMath::IsFinite(Settings->mHighestWorldLocation) ||
        Settings->mHighestWorldLocation <= Settings->mLowestWorldLocation) return false;
    FTexturePlatformData* Platform = Texture->GetPlatformData();
    if (!Platform || Platform->Mips.Num() == 0) return false;
    FTexture2DMipMap& Mip = Platform->Mips[0];
    const int32 Size = Mip.SizeX;
    if (Size != 2048 || Mip.SizeY != Size || Mip.BulkData.GetBulkDataSize() != int64(Size) * Size * sizeof(uint16)) return false;
    const void* Bytes = Mip.BulkData.LockReadOnly();
    if (!Bytes) { Mip.BulkData.Unlock(); return false; }
    BakedHeights.SetNumUninitialized(Size * Size);
    FMemory::Memcpy(BakedHeights.GetData(), Bytes, Size * Size * sizeof(uint16));
    Mip.BulkData.Unlock();
    BakedSize = Size;
    LowestHeight = Settings->mLowestWorldLocation;
    HighestHeight = Settings->mHighestWorldLocation;

    return true;
}

uint8 UGeographTerrain::FogThreshold(int32 FX, int32 FY)
{
    if (FogThresholdValid.Num() != FogSize * FogSize)
    {
        FogThresholds.Init(255, FogSize * FogSize);
        FogThresholdValid.Init(0, FogSize * FogSize);
    }
    const int32 Index = FY * FogSize + FX;
    if (!FogThresholdValid[Index])
    {
        if (!BakedSize) return 255;
        const int32 Size = BakedSize;
        // Bound every bilinear height sample in the fog texel's footprint,
        // including both possible edge-addressing modes.
            const int32 X0 = FMath::FloorToInt((FX - 0.5) * Size / FogSize - 0.5);
            const int32 X1 = FMath::CeilToInt((FX + 1.5) * Size / FogSize - 0.5);
            const int32 Y0 = FMath::FloorToInt((FY - 0.5) * Size / FogSize - 0.5);
            const int32 Y1 = FMath::CeilToInt((FY + 1.5) * Size / FogSize - 0.5);
            float Maximum = 0.0f;
            bool bValid = true;
            for (int32 Y = Y0; Y <= Y1 && bValid; ++Y)
                for (int32 X = X0; X <= X1 && bValid; ++X)
                    for (int32 AddressY = 0; AddressY < (Y < 0 || Y >= Size ? 2 : 1) && bValid; ++AddressY)
                        for (int32 AddressX = 0; AddressX < (X < 0 || X >= Size ? 2 : 1); ++AddressX)
                        {
                            const int32 PX = AddressX ? (X + Size) % Size : FMath::Clamp(X, 0, Size - 1);
                            const int32 PY = AddressY ? (Y + Size) % Size : FMath::Clamp(Y, 0, Size - 1);
                            FFloat16 Value;
                            Value.Encoded = BakedHeights[PY * Size + PX];
                            const float Height = Value.GetFloat();
                            if (!FMath::IsFinite(Height) || Height < 0.0f || Height > 1.0f) { bValid = false; break; }
                            Maximum = FMath::Max(Maximum, Height);
                        }
            // The material's displayed floor is 0.058824, slightly above 15/255.
            FogThresholds[FY * FogSize + FX] = bValid ? uint8(FMath::CeilToInt(FMath::Max(Maximum, 0.058824f) * 255.0f)) : 255;
        FogThresholdValid[Index] = 1;
    }
    return FogThresholds[Index];
}

bool UGeographTerrain::BakedHeightAt(FVector2D Position, float& Height) const
{
    if (BakedSize == 0 || Position.X < TerrainWest || Position.Y < TerrainNorth ||
        Position.X >= TerrainWest + MapSpan || Position.Y >= TerrainNorth + MapSpan) return false;
    const double X = FMath::Clamp((Position.X - TerrainWest) / MapSpan * BakedSize - 0.5, 0.0, double(BakedSize - 1));
    const double Y = FMath::Clamp((Position.Y - TerrainNorth) / MapSpan * BakedSize - 0.5, 0.0, double(BakedSize - 1));
    const int32 X0 = FMath::FloorToInt(X), Y0 = FMath::FloorToInt(Y);
    const int32 X1 = FMath::Min(X0 + 1, BakedSize - 1), Y1 = FMath::Min(Y0 + 1, BakedSize - 1);
    auto Value = [this](int32 PX, int32 PY) { FFloat16 V; V.Encoded = BakedHeights[PY * BakedSize + PX]; return V.GetFloat(); };
    const float A = Value(X0, Y0), B = Value(X1, Y0), C = Value(X0, Y1), D = Value(X1, Y1);
    if (!FMath::IsFinite(A) || !FMath::IsFinite(B) || !FMath::IsFinite(C) || !FMath::IsFinite(D) ||
        A < 0 || A > 1 || B < 0 || B > 1 || C < 0 || C > 1 || D < 0 || D > 1) return false;
    const float Normalized = FMath::Lerp(FMath::Lerp(A, B, float(X - X0)), FMath::Lerp(C, D, float(X - X0)), float(Y - Y0));
    Height = FMath::Lerp(LowestHeight, HighestHeight, Normalized);
    return true;
}

bool UGeographTerrain::HeightAt(FIntPoint Grid, float& Height, bool* bBudgetPending)
{
    const double Now = FPlatformTime::Seconds();
    FHeightEntry* Entry = Heights.Find(Grid);
    if (Entry && Entry->bValid) { Height = Entry->Height; return true; }
    if (Entry && Now < Entry->RetryAfter) return false;
    if (BudgetFrame != GFrameCounter) { BudgetFrame = GFrameCounter; TracesThisFrame = 0; }
    if (TracesThisFrame >= TerrainTraceBudget) { if (bBudgetPending) *bBudgetPending = true; return false; }
    UWorld* World = GetWorld();
    if (!World) return false;
    const FVector Start(Grid.X * GridSpacing, Grid.Y * GridSpacing, 500000.0);
    const FVector End(Grid.X * GridSpacing, Grid.Y * GridSpacing, -500000.0);
    FCollisionQueryParams Params(SCENE_QUERY_STAT(GeographTerrain), false);
    FCollisionObjectQueryParams Objects(ECC_WorldStatic);
    FHitResult Hit;
    int32 Attempt = 0;
    for (; Attempt < 4 && TracesThisFrame < TerrainTraceBudget; ++Attempt)
    {
        ++TracesThisFrame;
        if (!World->LineTraceSingleByObjectType(Hit, Start, End, Objects, Params)) { Attempt = 4; break; }
        AActor* Actor = Hit.GetActor();
        if (!Actor || !Actor->IsA<AFGBuildable>())
        {
            if (!FMath::IsFinite(Hit.ImpactPoint.Z) || Hit.ImpactPoint.Z < End.Z || Hit.ImpactPoint.Z > Start.Z)
            {
                Attempt = 4;
                break;
            }
            FHeightEntry& Found = Heights.FindOrAdd(Grid);
            Found.Height = Hit.ImpactPoint.Z;
            Found.bValid = true;
            ++HeightRevision;
            Height = Found.Height;
            return true;
        }
        Params.AddIgnoredActor(Actor);
    }
    if (Attempt < 4 && TracesThisFrame >= TerrainTraceBudget) { if (bBudgetPending) *bBudgetPending = true; return false; }
    FHeightEntry& Missing = Heights.FindOrAdd(Grid);
    Missing.RetryAfter = Now + 5.0;
    return false;
}

bool UGeographTerrain::Sample(FVector2D Position, float& Height, float& Slope01, bool* bBudgetPending)
{
    if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y) ||
        Position.X < TerrainWest || Position.Y < TerrainNorth || Position.X >= TerrainWest + MapSpan || Position.Y >= TerrainNorth + MapSpan) return false;
    const FIntPoint Grid(FMath::RoundToInt(Position.X / GridSpacing), FMath::RoundToInt(Position.Y / GridSpacing));
    const FVector2D Center(Grid.X * GridSpacing, Grid.Y * GridSpacing);
    const FVector2D Radius(GridSpacing, GridSpacing);
    if (!IsRevealed(Position, Position) || !IsRevealed(Center - Radius, Center + Radius)) return false;
    float Left = 0.0f;
    float Right = 0.0f;
    float Up = 0.0f;
    float Down = 0.0f;
    const bool bBaked = LoadBakedHeights() && BakedHeightAt(Center, Height) &&
        BakedHeightAt(Center + FVector2D(-GridSpacing, 0), Left) && BakedHeightAt(Center + FVector2D(GridSpacing, 0), Right) &&
        BakedHeightAt(Center + FVector2D(0, -GridSpacing), Up) && BakedHeightAt(Center + FVector2D(0, GridSpacing), Down);
    if (!bBaked && (!HeightAt(Grid, Height, bBudgetPending) || !HeightAt(Grid + FIntPoint(-1, 0), Left, bBudgetPending) ||
        !HeightAt(Grid + FIntPoint(1, 0), Right, bBudgetPending) || !HeightAt(Grid + FIntPoint(0, -1), Up, bBudgetPending) ||
        !HeightAt(Grid + FIntPoint(0, 1), Down, bBudgetPending))) return false;
    const float DX = FMath::Max(FMath::Abs(Right - Height), FMath::Abs(Height - Left)) / GridSpacing;
    const float DY = FMath::Max(FMath::Abs(Down - Height), FMath::Abs(Height - Up)) / GridSpacing;
    Slope01 = FMath::Clamp(FMath::Sqrt(DX * DX + DY * DY), 0.0f, 1.0f);
    return true;
}
