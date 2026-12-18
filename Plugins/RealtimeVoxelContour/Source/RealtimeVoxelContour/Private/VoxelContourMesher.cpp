#include "VoxelContourMesher.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

namespace VoxelContour
{
namespace
{
const FIntVector Axes[3] = { FIntVector(1, 0, 0), FIntVector(0, 1, 0), FIntVector(0, 0, 1) };

FIntVector ClampGrid(FIntVector P, FIntVector Min, FIntVector Max)
{
    return FIntVector(
        FMath::Clamp(P.X, Min.X, Max.X),
        FMath::Clamp(P.Y, Min.Y, Max.Y),
        FMath::Clamp(P.Z, Min.Z, Max.Z));
}

struct FHermite
{
    FVector Point;
    FVector Normal;
    float Interior;
};

FVector Gradient(const FSource& Source, const TArray<float>& Distance, FIntVector P)
{
    FVector Result;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const FIntVector Max = Source.Dimensions - FIntVector(1);
        const FIntVector Lo = ClampGrid(P - Axes[Axis], FIntVector(0), Max);
        const FIntVector Hi = ClampGrid(P + Axes[Axis], FIntVector(0), Max);
        Result[Axis] = Distance[Source.Index(Hi)] - Distance[Source.Index(Lo)];
    }
    return Result;
}

FHermite EdgeSample(const FSource& Source, const TArray<float>& Distance, FIntVector P, int32 Axis)
{
    const FIntVector Q = P + Axes[Axis];
    const int32 A = Source.Index(P);
    const int32 B = Source.Index(Q);
    const float DA = Distance[A], DB = Distance[B];
    const FVector AxisVector(Axes[Axis]);
    const FVector Start = Source.Position(P);
    const double Sign = DA < 0 ? 1.0 : -1.0;
    const int32 BakedIndex = Source.HermiteLookup[3 * A + Axis];
    if (BakedIndex != INDEX_NONE && DA == Source.Distance[A] && DB == Source.Distance[B])
    {
        const FVoxelHermiteEdge& Baked = Source.Hermite[BakedIndex];
        FVector Normal = FVector(Baked.Normal).GetSafeNormal();
        if (!Normal.IsNearlyZero())
        {
            if (Normal[Axis] * Sign < 0.0)
            {
                Normal *= -1.0;
            }
            return { Start + AxisVector * (Baked.Fraction * Source.CellSize), Normal, 0.0f };
        }
    }

    const float T = DA / (DA - DB);
    FVector Normal = FMath::Lerp(Gradient(Source, Distance, P), Gradient(Source, Distance, Q), T).GetSafeNormal();
    if (Normal.IsNearlyZero() || Normal[Axis] * Sign < 0.0)
    {
        Normal = AxisVector * Sign;
    }
    const float Original = FMath::Lerp(Source.Distance[A], Source.Distance[B], T);
    const float Interior = FMath::Clamp(-Original / (Source.CellSize * 0.65f), 0.0f, 1.0f);
    return { Start + AxisVector * (T * Source.CellSize), Normal, Interior };
}

// Solve the normal equations relative to the mean intersection. Regularization
// keeps the solution near that mean along directions unconstrained by the planes.
FVector SolveReduced(const double (&ATA)[3][3], FVector RHS, FVector Fixed, const int32* Free, int32 Count)
{
    double Work[3][4] = {};
    for (int32 Row = 0; Row < Count; ++Row)
    {
        const int32 I = Free[Row];
        Work[Row][Count] = RHS[I];
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            Work[Row][Count] -= ATA[I][Axis] * Fixed[Axis];
        }
        for (int32 Col = 0; Col < Count; ++Col)
        {
            Work[Row][Col] = ATA[I][Free[Col]];
        }
    }
    for (int32 Col = 0; Col < Count; ++Col)
    {
        for (int32 Row = Col + 1; Row < Count; ++Row)
        {
            const double Ratio = Work[Row][Col] / Work[Col][Col];
            for (int32 J = Col + 1; J <= Count; ++J)
            {
                Work[Row][J] -= Ratio * Work[Col][J];
            }
        }
    }
    for (int32 Row = Count - 1; Row >= 0; --Row)
    {
        double Value = Work[Row][Count];
        for (int32 Col = Row + 1; Col < Count; ++Col)
        {
            Value -= Work[Row][Col] * Fixed[Free[Col]];
        }
        Fixed[Free[Row]] = Value / Work[Row][Row];
    }
    return Fixed;
}

FVector FitVertex(TConstArrayView<FHermite> Edges, FVector CellMin, double Size)
{
    FVector Mean = FVector::ZeroVector;
    for (const FHermite& Edge : Edges)
    {
        Mean += Edge.Point;
    }
    Mean /= Edges.Num();

    constexpr double Regularization = 1e-5;
    double ATA[3][3] = {{Regularization, 0, 0}, {0, Regularization, 0}, {0, 0, Regularization}};
    FVector RHS = FVector::ZeroVector;
    for (const FHermite& Edge : Edges)
    {
        const double Offset = FVector::DotProduct(Edge.Normal, Edge.Point - Mean);
        RHS += Edge.Normal * Offset;
        for (int32 Row = 0; Row < 3; ++Row)
        {
            for (int32 Col = 0; Col < 3; ++Col)
            {
                ATA[Row][Col] += Edge.Normal[Row] * Edge.Normal[Col];
            }
        }
    }
    const FVector Lo = CellMin - Mean + FVector(Size * 1e-4);
    const FVector Hi = CellMin - Mean + FVector(Size * (1.0 - 1e-4));
    const FBox Bounds(Lo, Hi);
    const int32 All[3] = {0, 1, 2};
    const FVector Unbounded = SolveReduced(ATA, RHS, FVector::ZeroVector, All, 3);
    if (Bounds.IsInsideOrOn(Unbounded))
    {
        return Mean + Unbounded;
    }

    // The constrained optimum lies on a face, edge or corner of the cell.
    FVector Best = Bounds.GetClosestPointTo(Unbounded);
    auto Energy = [&](FVector X)
    {
        double Error = Regularization * X.SquaredLength();
        for (const FHermite& Edge : Edges)
        {
            Error += FMath::Square(FVector::DotProduct(Edge.Normal, Mean + X - Edge.Point));
        }
        return Error;
    };
    double BestError = Energy(Best);
    for (int32 State = 1; State < 27; ++State)
    {
        int32 Free[3];
        int32 Count = 0;
        FVector Fixed = FVector::ZeroVector;
        int32 Code = State;
        for (int32 Axis = 0; Axis < 3; ++Axis, Code /= 3)
        {
            switch (Code % 3)
            {
            case 0: Free[Count++] = Axis; break;
            case 1: Fixed[Axis] = Lo[Axis]; break;
            case 2: Fixed[Axis] = Hi[Axis]; break;
            }
        }
        const FVector Candidate = SolveReduced(ATA, RHS, Fixed, Free, Count);
        if (Bounds.IsInsideOrOn(Candidate))
        {
            const double Error = Energy(Candidate);
            if (Error < BestError)
            {
                Best = Candidate;
                BestError = Error;
            }
        }
    }
    return Mean + Best;
}

struct FCellVertex
{
    FVector Position;
    FVector Normal;
    bool bComputed = false;
};

FCellVertex FitCell(const FSource& Source, const TArray<float>& Distance, FIntVector Cell)
{
    TArray<FHermite, TInlineAllocator<12>> Edges;
    FVector Average = FVector::ZeroVector;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        const FIntVector U = Axes[(Axis + 1) % 3];
        const FIntVector V = Axes[(Axis + 2) % 3];
        for (int32 Corner = 0; Corner < 4; ++Corner)
        {
            const FIntVector P = Cell + U * (Corner & 1) + V * (Corner >> 1);
            const float A = Distance[Source.Index(P)];
            const float B = Distance[Source.Index(P + Axes[Axis])];
            if ((A < 0) != (B < 0))
            {
                const FHermite Edge = EdgeSample(Source, Distance, P, Axis);
                Average += Edge.Normal;
                Edges.Add(Edge);
            }
        }
    }
    check(!Edges.IsEmpty());
    return { FitVertex(Edges, Source.Position(Cell), Source.CellSize), Average.GetSafeNormal(), true };
}
}

FSource::FSource(const UVoxelContourVolume& Asset)
    : Dimensions(Asset.Dimensions), Origin(Asset.Origin), CellSize(Asset.CellSize)
    , Distance(Asset.SignedDistance), Hermite(Asset.HermiteEdges)
{
    HermiteLookup.Init(INDEX_NONE, 3 * Distance.Num());
    for (int32 Index = 0; Index < Hermite.Num(); ++Index)
    {
        if (HermiteLookup.IsValidIndex(Hermite[Index].EdgeIndex))
        {
            HermiteLookup[Hermite[Index].EdgeIndex] = Index;
        }
    }
}

int32 FSource::Index(FIntVector P) const
{
    return P.X + Dimensions.X * (P.Y + Dimensions.Y * P.Z);
}

FIntVector FSource::ChunkCounts() const
{
    const FIntVector Cells = Dimensions - FIntVector(1);
    return FIntVector::DivideAndRoundUp(Cells, ChunkSize);
}

FVector FSource::Position(FIntVector P) const
{
    return Origin + FVector(P) * CellSize;
}

FChunkMesh BuildChunk(const FSource& Source, const TArray<float>& Distance, FIntVector Chunk)
{
    FChunkMesh Mesh;
    Mesh.Chunk = Chunk;
    const FIntVector Start = Chunk * ChunkSize;
    const FIntVector End = ClampGrid(Start + FIntVector(ChunkSize), FIntVector(0), Source.Dimensions - FIntVector(1));
    const FIntVector CacheSize = End - Start + FIntVector(1);
    const FIntVector HaloStart = Start - FIntVector(1);
    TArray<FCellVertex> Cache;
    Cache.SetNum(CacheSize.X * CacheSize.Y * CacheSize.Z);
    auto GetVertex = [&](FIntVector Cell) -> const FCellVertex&
    {
        const FIntVector P = Cell - HaloStart;
        FCellVertex& Vertex = Cache[P.X + CacheSize.X * (P.Y + CacheSize.Y * P.Z)];
        if (!Vertex.bComputed)
        {
            Vertex = FitCell(Source, Distance, Cell);
        }
        return Vertex;
    };

    // Each grid edge has one owner. Incident cells in the halo are fitted from
    // the same global samples, so edits across a chunk boundary produce matching vertices.
    for (int32 Z = Start.Z; Z < End.Z; ++Z)
    for (int32 Y = Start.Y; Y < End.Y; ++Y)
    for (int32 X = Start.X; X < End.X; ++X)
    {
        const FIntVector P(X, Y, Z);
        const bool bInside = Distance[Source.Index(P)] < 0;
        for (int32 Axis = 0; Axis < 3; ++Axis)
        {
            const int32 U = (Axis + 1) % 3, V = (Axis + 2) % 3;
            if (P[U] == 0 || P[V] == 0 || bInside == (Distance[Source.Index(P + Axes[Axis])] < 0))
            {
                continue;
            }
            const FHermite Edge = EdgeSample(Source, Distance, P, Axis);
            const FIntVector Cells[4] = {P - Axes[U] - Axes[V], P - Axes[V], P, P - Axes[U]};
            const int32 Base = Mesh.Positions.Num();
            for (const FIntVector Cell : Cells)
            {
                const FCellVertex& Vertex = GetVertex(Cell);
                Mesh.Positions.Add(Vertex.Position);
                const bool bSmooth = FVector::DotProduct(Vertex.Normal, Edge.Normal) > 0.83;
                Mesh.Normals.Add(bSmooth ? Vertex.Normal : Edge.Normal);
                Mesh.Colors.Add(FLinearColor(Edge.Interior, 0, 0, 1));
            }
            auto AddTriangle = [&](int32 A, int32 B, int32 C)
            {
                if (bInside)
                {
                    Swap(B, C); // Unreal's front-face winding is clockwise.
                }
                Mesh.Triangles.Append({Base + A, Base + B, Base + C});
            };
            const double AC = FVector::DistSquared(Mesh.Positions[Base], Mesh.Positions[Base + 2]);
            const double BD = FVector::DistSquared(Mesh.Positions[Base + 1], Mesh.Positions[Base + 3]);
            if (AC <= BD)
            {
                AddTriangle(0, 1, 2);
                AddTriangle(0, 2, 3);
            }
            else
            {
                AddTriangle(0, 1, 3);
                AddTriangle(1, 2, 3);
            }
        }
    }
    return Mesh;
}

float Interpolate(const FSource& Source, const TArray<float>& Distance, FVector Position)
{
    const FVector P = (Position - Source.Origin) / Source.CellSize;
    const FIntVector Cell(FMath::FloorToInt(P.X), FMath::FloorToInt(P.Y), FMath::FloorToInt(P.Z));
    if (Cell != ClampGrid(Cell, FIntVector(0), Source.Dimensions - FIntVector(2)))
    {
        return Source.CellSize;
    }
    const FVector T = P - FVector(Cell);
    const auto Sample = [&](int32 X, int32 Y, int32 Z) { return Distance[Source.Index(Cell + FIntVector(X, Y, Z))]; };
    const auto Slice = [&](int32 Z)
    {
        return FMath::Lerp(FMath::Lerp(Sample(0, 0, Z), Sample(1, 0, Z), T.X),
            FMath::Lerp(Sample(0, 1, Z), Sample(1, 1, Z), T.X), T.Y);
    };
    return FMath::Lerp(Slice(0), Slice(1), T.Z);
}

bool Raycast(const FSource& Source, const TArray<float>& Distance, FVector Start, FVector End, FVector& OutHit)
{
    const FVector Ray = End - Start;
    const FVector Min = Source.Origin;
    const FVector Max = Source.Position(Source.Dimensions - FIntVector(1));
    double First = 0.0, Last = 1.0;
    for (int32 Axis = 0; Axis < 3; ++Axis)
    {
        if (FMath::IsNearlyZero(Ray[Axis]))
        {
            if (Start[Axis] < Min[Axis] || Start[Axis] > Max[Axis])
            {
                return false;
            }
            continue;
        }
        double A = (Min[Axis] - Start[Axis]) / Ray[Axis];
        double B = (Max[Axis] - Start[Axis]) / Ray[Axis];
        if (A > B)
        {
            Swap(A, B);
        }
        First = FMath::Max(A, First);
        Last = FMath::Min(B, Last);
    }
    if (First >= Last || Ray.IsNearlyZero())
    {
        return false;
    }
    const double Step = Source.CellSize * 0.35 / Ray.Length();
    double Prev = First;
    bool bPrevInside = Interpolate(Source, Distance, Start + Ray * Prev) < 0;
    for (double T = First; T < Last; )
    {
        T = FMath::Min(T + Step, Last);
        const bool bInside = Interpolate(Source, Distance, Start + Ray * T) < 0;
        if (bInside != bPrevInside)
        {
            double Lo = Prev, Hi = T;
            for (int32 Pass = 0; Pass < 10; ++Pass)
            {
                const double Mid = (Lo + Hi) * 0.5;
                if ((Interpolate(Source, Distance, Start + Ray * Mid) < 0) == bInside)
                {
                    Hi = Mid;
                }
                else
                {
                    Lo = Mid;
                }
            }
            OutHit = Start + Ray * ((Lo + Hi) * 0.5);
            return true;
        }
        Prev = T;
        bPrevInside = bInside;
    }
    return false;
}

bool SubtractSphere(const FSource& Source, TArray<float>& Distance, FVector Center, float Radius,
    FIntVector& ChangedMin, FIntVector& ChangedMax)
{
    const double Band = Source.CellSize * 2;
    const FVector GridCenter = (Center - Source.Origin) / Source.CellSize;
    const double Extent = (Radius + Band) / Source.CellSize;
    const FIntVector Last = Source.Dimensions - FIntVector(2);
    const FIntVector Min = ClampGrid(FIntVector(FMath::FloorToInt(GridCenter.X - Extent),
        FMath::FloorToInt(GridCenter.Y - Extent), FMath::FloorToInt(GridCenter.Z - Extent)), FIntVector(1), Last);
    const FIntVector Max = ClampGrid(FIntVector(FMath::CeilToInt(GridCenter.X + Extent),
        FMath::CeilToInt(GridCenter.Y + Extent), FMath::CeilToInt(GridCenter.Z + Extent)), FIntVector(1), Last);
    ChangedMin = Source.Dimensions;
    ChangedMax = FIntVector(-1);
    for (int32 Z = Min.Z; Z <= Max.Z; ++Z)
    for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
    for (int32 X = Min.X; X <= Max.X; ++X)
    {
        const FIntVector P(X, Y, Z);
        float& Sample = Distance[Source.Index(P)];
        const float Removal = Radius - FVector::Distance(Source.Position(P), Center);
        if (Removal > -Band && Removal > Sample + 1e-4f)
        {
            Sample = Removal;
            ChangedMin = FIntVector(FMath::Min(ChangedMin.X, X), FMath::Min(ChangedMin.Y, Y), FMath::Min(ChangedMin.Z, Z));
            ChangedMax = FIntVector(FMath::Max(ChangedMax.X, X), FMath::Max(ChangedMax.Y, Y), FMath::Max(ChangedMax.Z, Z));
        }
    }
    return ChangedMax.X >= 0;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVoxelContourCornerTest, "VoxelContour.QEF.RetainsCorner",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FVoxelContourCornerTest::RunTest(const FString& Parameters)
{
    const FHermite Samples[] = {
        { FVector(0.72, 0.15, 0.22), FVector(1, 0, 0), 0 },
        { FVector(0.12, 0.65, 0.25), FVector(0, 1, 0), 0 },
        { FVector(0.17, 0.21, 0.80), FVector(0, 0, 1), 0 },
    };
    const FVector Corner = FitVertex(MakeArrayView(Samples), FVector::ZeroVector, 1.0);
    return TestTrue(TEXT("Three surface planes meet at a sharp vertex"), Corner.Equals(FVector(0.72, 0.65, 0.80), 0.001));
}
#endif
}
