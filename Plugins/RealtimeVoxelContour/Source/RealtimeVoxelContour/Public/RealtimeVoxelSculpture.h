#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RealtimeVoxelSculpture.generated.h"

class UCameraComponent;
class UDecalComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class UStaticMeshComponent;
class UVoxelContourVolume;

namespace VoxelContour
{
struct FSource;
struct FChunkMesh;
}

UCLASS(Blueprintable)
class REALTIMEVOXELCONTOUR_API ARealtimeVoxelSculpture : public AActor
{
    GENERATED_BODY()

public:
    ARealtimeVoxelSculpture();

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    TObjectPtr<UVoxelContourVolume> Volume;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    TObjectPtr<UMaterialInterface> SurfaceMaterial;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour", meta = (ClampMin = "1.0"))
    float BrushRadius = 52.0f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Voxel Contour")
    bool bEnableDemoInput = true;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Voxel Contour")
    TObjectPtr<UStaticMeshComponent> EditorPreview;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Voxel Contour")
    TObjectPtr<UCameraComponent> DemoCamera;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Voxel Contour")
    TObjectPtr<UDecalComponent> Stencil;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Voxel Contour|Statistics")
    float LastFieldEditMs = 0;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Voxel Contour|Statistics")
    float LastMeshSubmitMs = 0;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Voxel Contour|Statistics")
    float LastWorkerMs = 0;

    UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Category = "Voxel Contour|Statistics")
    int32 LastRebuiltChunkCount = 0;

    UFUNCTION(BlueprintCallable, Category = "Voxel Contour")
    bool CarveAt(FVector WorldPosition);

    UFUNCTION(BlueprintCallable, Category = "Voxel Contour")
    void ResetVolume();

    UFUNCTION(BlueprintPure, Category = "Voxel Contour")
    bool IsMeshUpdatePending() const;

protected:
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
    UPROPERTY(Transient)
    TMap<FIntVector, TObjectPtr<UProceduralMeshComponent>> ChunkComponents;

    UPROPERTY(Transient)
    TMap<FIntVector, TObjectPtr<UProceduralMeshComponent>> CollisionComponents;

    TSharedPtr<const VoxelContour::FSource, ESPMode::ThreadSafe> Source;
    TArray<float> Distance;
    TSet<FIntVector> PendingChunks;
    TSet<FIntVector> EditedChunks;
    FVector StencilSupport = FVector::ZeroVector;
    double LastEditStart = 0;
    bool bHasStencilSupport = false;
    bool bBuilding = false;
    bool bShuttingDown = false;

    void ClickToCarve();
    void KickBuild();
    void ReceiveBuild(TArray<VoxelContour::FChunkMesh>&& Meshes, double WorkerMs);
    void SubmitChunk(const VoxelContour::FChunkMesh& Mesh);
    void AlignStencil();
    void RefreshStencil();
};
