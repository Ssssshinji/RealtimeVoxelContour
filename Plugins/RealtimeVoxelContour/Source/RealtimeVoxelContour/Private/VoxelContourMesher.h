#pragma once

#include "CoreMinimal.h"
#include "VoxelContourVolume.h"

namespace VoxelContour
{
inline constexpr int32 ChunkSize = 16;

struct FSource
{
    FIntVector Dimensions;
    FVector Origin;
    float CellSize;
    TArray<float> Distance;
    TArray<FVoxelHermiteEdge> Hermite;
    TArray<int32> HermiteLookup;

    explicit FSource(const UVoxelContourVolume& Asset);
    int32 Index(FIntVector P) const;
    FIntVector ChunkCounts() const;
    FVector Position(FIntVector P) const;
};

struct FChunkMesh
{
    FIntVector Chunk;
    TArray<FVector> Positions;
    TArray<FVector> Normals;
    TArray<int32> Triangles;
    TArray<FLinearColor> Colors;
};

FChunkMesh BuildChunk(const FSource& Source, const TArray<float>& Distance, FIntVector Chunk);
float Interpolate(const FSource& Source, const TArray<float>& Distance, FVector Position);
bool Raycast(const FSource& Source, const TArray<float>& Distance, FVector Start, FVector End, FVector& OutHit);

// Returns changed sample bounds, inclusive, for dirty-chunk tracking.
bool SubtractSphere(const FSource& Source, TArray<float>& Distance, FVector Center, float Radius,
    FIntVector& ChangedMin, FIntVector& ChangedMax);
}
