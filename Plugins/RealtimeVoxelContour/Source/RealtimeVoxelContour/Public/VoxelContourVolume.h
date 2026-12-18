#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "VoxelContourVolume.generated.h"

USTRUCT(BlueprintType)
struct REALTIMEVOXELCONTOUR_API FVoxelHermiteEdge
{
    GENERATED_BODY()

    // Linear sample index times three, plus the positive edge axis.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    int32 EdgeIndex = INDEX_NONE;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    float Fraction = 0.5f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    FVector3f Normal = FVector3f::ZeroVector;
};

UCLASS(BlueprintType)
class REALTIMEVOXELCONTOUR_API UVoxelContourVolume : public UDataAsset
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    FIntVector Dimensions = FIntVector::ZeroValue;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    FVector Origin = FVector::ZeroVector;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    float CellSize = 5.0f;

    // Row-major, X first. Negative samples are inside the solid.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    TArray<float> SignedDistance;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    TArray<FVoxelHermiteEdge> HermiteEdges;
};
