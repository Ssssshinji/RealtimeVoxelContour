#include "RealtimeVoxelSculpture.h"

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Camera/CameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/InputComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "ProceduralMeshComponent.h"
#include "VoxelContourCollisionComponent.h"
#include "VoxelContourMesher.h"

DEFINE_LOG_CATEGORY_STATIC(LogVoxelContour, Log, All);

ARealtimeVoxelSculpture::ARealtimeVoxelSculpture()
{
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
    EditorPreview = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("EditorPreview"));
    EditorPreview->SetupAttachment(RootComponent);
    EditorPreview->SetHiddenInGame(true);
    EditorPreview->SetCollisionEnabled(ECollisionEnabled::NoCollision);

    DemoCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("DemoCamera"));
    DemoCamera->SetupAttachment(RootComponent);
    DemoCamera->SetRelativeLocationAndRotation(FVector(-755, 455, 345), FRotator(-9, -31.1, 0));
    DemoCamera->SetFieldOfView(60.0f);

    Stencil = CreateDefaultSubobject<UDecalComponent>(TEXT("Stencil"));
    Stencil->SetupAttachment(RootComponent);
    Stencil->SetRelativeLocation(FVector(-104.5, 46.75, 208.25));
    Stencil->DecalSize = FVector(7, 35, 35);
    Stencil->SetFadeScreenSize(0.0f);
}

void ARealtimeVoxelSculpture::BeginPlay()
{
    Super::BeginPlay();
    if (!Volume || !FMath::IsFinite(Volume->CellSize) || Volume->CellSize <= 0.0f)
    {
        UE_LOG(LogVoxelContour, Warning, TEXT("%s requires a signed-distance volume"), *GetName());
        return;
    }
    const FIntVector Size = Volume->Dimensions;
    const int64 Count = int64(Size.X) * Size.Y * Size.Z;
    if (Size.GetMin() < 4 || Size.GetMax() > 512 || Count != Volume->SignedDistance.Num())
    {
        UE_LOG(LogVoxelContour, Error, TEXT("%s has invalid volume dimensions"), *GetName());
        return;
    }

    Source = MakeShared<VoxelContour::FSource, ESPMode::ThreadSafe>(*Volume);
    Distance = Source->Distance;
    AlignStencil();
    const FIntVector Chunks = Source->ChunkCounts();
    for (int32 Z = 0; Z < Chunks.Z; ++Z)
    for (int32 Y = 0; Y < Chunks.Y; ++Y)
    for (int32 X = 0; X < Chunks.X; ++X)
    {
        PendingChunks.Add(FIntVector(X, Y, Z));
    }
    KickBuild();

    if (bEnableDemoInput)
    {
        if (APlayerController* Controller = GetWorld()->GetFirstPlayerController())
        {
            EnableInput(Controller);
            Controller->SetViewTarget(this);
            Controller->SetShowMouseCursor(true);
            FInputModeGameAndUI Mode;
            Mode.SetHideCursorDuringCapture(false);
            Controller->SetInputMode(Mode);
            InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &ThisClass::ClickToCarve);
            InputComponent->BindKey(EKeys::R, IE_Pressed, this, &ThisClass::ResetVolume);
        }
    }
}

void ARealtimeVoxelSculpture::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
    bShuttingDown = true;
    Super::EndPlay(EndPlayReason);
}

bool ARealtimeVoxelSculpture::CarveAt(FVector WorldPosition)
{
    if (!Source || bShuttingDown || !FMath::IsFinite(BrushRadius) || BrushRadius <= 0 || WorldPosition.ContainsNaN())
    {
        return false;
    }
    const double Start = FPlatformTime::Seconds();
    const FVector LocalPosition = GetActorTransform().InverseTransformPosition(WorldPosition);
    FIntVector Lo, Hi;
    if (!VoxelContour::SubtractSphere(*Source, Distance, LocalPosition, BrushRadius, Lo, Hi))
    {
        return false;
    }

    // Two samples cover the gradient stencil and the incident cells of an owned edge.
    const FIntVector Min = (Lo - FIntVector(2)).ComponentMax(FIntVector(0)) / VoxelContour::ChunkSize;
    const FIntVector Max = ((Hi + FIntVector(2)) / VoxelContour::ChunkSize).ComponentMin(Source->ChunkCounts() - FIntVector(1));
    for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
    for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
    for (int32 X = Min.X; X <= Max.X; ++X)
    {
        const FIntVector Chunk(X, Y, Z);
        PendingChunks.Add(Chunk);
        EditedChunks.Add(Chunk);
    }
    LastEditStart = Start;
    LastFieldEditMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    KickBuild();
    return true;
}

void ARealtimeVoxelSculpture::ResetVolume()
{
    if (!Source || EditedChunks.IsEmpty() || bShuttingDown)
    {
        return;
    }
    LastEditStart = FPlatformTime::Seconds();
    Distance = Source->Distance;
    PendingChunks.Append(EditedChunks);
    EditedChunks.Reset();
    LastFieldEditMs = (FPlatformTime::Seconds() - LastEditStart) * 1000.0;
    KickBuild();
}

bool ARealtimeVoxelSculpture::IsMeshUpdatePending() const
{
    return bBuilding || !PendingChunks.IsEmpty();
}

void ARealtimeVoxelSculpture::ClickToCarve()
{
    APlayerController* Controller = GetWorld()->GetFirstPlayerController();
    FVector Start, Direction, Hit;
    if (!Source || !Controller || !Controller->DeprojectMousePositionToWorld(Start, Direction))
    {
        return;
    }
    const FTransform Transform = GetActorTransform();
    // The editable field is authoritative even when the previous Chaos cook is finishing.
    if (VoxelContour::Raycast(*Source, Distance, Transform.InverseTransformPosition(Start),
        Transform.InverseTransformPosition(Start + Direction * 10000.0), Hit))
    {
        CarveAt(Transform.TransformPosition(Hit));
    }
}

void ARealtimeVoxelSculpture::KickBuild()
{
    if (bBuilding || PendingChunks.IsEmpty() || bShuttingDown)
    {
        return;
    }
    bBuilding = true;
    TArray<FIntVector> Chunks = PendingChunks.Array();
    PendingChunks.Reset();
    const TWeakObjectPtr<ARealtimeVoxelSculpture> WeakSculpture(this);
    Async(EAsyncExecution::ThreadPool, [WeakSculpture, Field = Source, Snapshot = Distance, Chunks = MoveTemp(Chunks)]()
    {
        const double Start = FPlatformTime::Seconds();
        TArray<VoxelContour::FChunkMesh> Results;
        Results.SetNum(Chunks.Num());
        ParallelFor(Chunks.Num(), [&](int32 Index)
        {
            Results[Index] = VoxelContour::BuildChunk(*Field, Snapshot, Chunks[Index]);
        });
        const double WorkerMs = (FPlatformTime::Seconds() - Start) * 1000.0;
        AsyncTask(ENamedThreads::GameThread, [WeakSculpture, Results = MoveTemp(Results), WorkerMs]() mutable
        {
            if (ARealtimeVoxelSculpture* Actor = WeakSculpture.Get(); Actor && !Actor->bShuttingDown)
            {
                Actor->ReceiveBuild(MoveTemp(Results), WorkerMs);
            }
        });
    });
}

void ARealtimeVoxelSculpture::ReceiveBuild(TArray<VoxelContour::FChunkMesh>&& Meshes, double WorkerMs)
{
    int32 Submitted = 0;
    for (const VoxelContour::FChunkMesh& Mesh : Meshes)
    {
        // A newer edit may have invalidated this snapshot while the worker was fitting it.
        if (!PendingChunks.Contains(Mesh.Chunk))
        {
            SubmitChunk(Mesh);
            ++Submitted;
        }
    }
    bBuilding = false;
    LastRebuiltChunkCount = Submitted;
    LastWorkerMs = WorkerMs;
    if (PendingChunks.IsEmpty())
    {
        RefreshStencil();
        if (LastEditStart > 0)
        {
            LastMeshSubmitMs = (FPlatformTime::Seconds() - LastEditStart) * 1000.0;
            UE_LOG(LogVoxelContour, Log, TEXT("Edit: field %.3f ms, contour %.3f ms, mesh submitted in %.3f ms (%d chunks)"),
                LastFieldEditMs, LastWorkerMs, LastMeshSubmitMs, LastRebuiltChunkCount);
            LastEditStart = 0;
        }
    }
    KickBuild();
}

void ARealtimeVoxelSculpture::SubmitChunk(const VoxelContour::FChunkMesh& Mesh)
{
    UProceduralMeshComponent* Render = ChunkComponents.FindRef(Mesh.Chunk);
    UProceduralMeshComponent* Collision = CollisionComponents.FindRef(Mesh.Chunk);
    if (Mesh.Triangles.IsEmpty())
    {
        if (Render)
        {
            Render->DestroyComponent();
            ChunkComponents.Remove(Mesh.Chunk);
        }
        if (Collision)
        {
            Collision->DestroyComponent();
            CollisionComponents.Remove(Mesh.Chunk);
        }
        return;
    }
    if (!Render)
    {
        Render = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
        Render->SetupAttachment(RootComponent);
        Render->SetCanEverAffectNavigation(false);
        Render->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Render->SetMaterial(0, SurfaceMaterial);
        Render->RegisterComponent();
        ChunkComponents.Add(Mesh.Chunk, Render);
    }
    if (!Collision)
    {
        Collision = NewObject<UVoxelContourCollisionComponent>(this, NAME_None, RF_Transient);
        Collision->SetupAttachment(RootComponent);
        Collision->bUseAsyncCooking = true;
        Collision->bUseComplexAsSimpleCollision = true;
        Collision->SetCanEverAffectNavigation(false);
        Collision->SetCollisionProfileName(TEXT("BlockAll"));
        Collision->SetGenerateOverlapEvents(false);
        Collision->RegisterComponent();
        CollisionComponents.Add(Mesh.Chunk, Collision);
    }
    Render->CreateMeshSection_LinearColor(0, Mesh.Positions, Mesh.Triangles, Mesh.Normals,
        TArray<FVector2D>(), Mesh.Colors, TArray<FProcMeshTangent>(), false);
    Collision->CreateMeshSection_LinearColor(0, Mesh.Positions, Mesh.Triangles, TArray<FVector>(),
        TArray<FVector2D>(), TArray<FLinearColor>(), TArray<FProcMeshTangent>(), true);
}

void ARealtimeVoxelSculpture::AlignStencil()
{
    const FVector Anchor = Stencil->GetRelativeLocation();
    const FVector Forward = Stencil->GetRelativeRotation().Vector();
    bHasStencilSupport = Stencil->GetDecalMaterial() && VoxelContour::Raycast(*Source, Distance,
        Anchor - Forward * 13.0, Anchor + Forward * 20.0, StencilSupport);
    if (bHasStencilSupport)
    {
        Stencil->SetRelativeLocation(StencilSupport - Forward * 2.5);
    }
    Stencil->SetVisibility(false);
}

void ARealtimeVoxelSculpture::RefreshStencil()
{
    const FVector Offset = Stencil->GetRelativeRotation().Vector() * (Source->CellSize * 0.72);
    FVector Hit;
    Stencil->SetVisibility(bHasStencilSupport && VoxelContour::Raycast(*Source, Distance,
        StencilSupport - Offset, StencilSupport + Offset, Hit));
}
