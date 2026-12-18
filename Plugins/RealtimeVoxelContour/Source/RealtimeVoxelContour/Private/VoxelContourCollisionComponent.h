#pragma once

#include "ProceduralMeshComponent.h"
#include "VoxelContourCollisionComponent.generated.h"

// An async cook replaces its BodySetup. A collision-only chunk must never give
// a render proxy a pointer to that replaceable BodySetup.
UCLASS()
class UVoxelContourCollisionComponent final : public UProceduralMeshComponent
{
    GENERATED_BODY()

public:
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override { return nullptr; }
};
