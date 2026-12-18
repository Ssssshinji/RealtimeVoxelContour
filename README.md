# RealtimeVoxelContour（实时体素雕刻 / 对偶轮廓）

在运行时把 **SDF（有符号距离场）体数据** 转成可破坏的网格：基于 **Dual Contouring（对偶轮廓）+ Hermite 边**，支持鼠标实时挖洞、分块增量重建，并用 `ProceduralMeshComponent` 输出渲染与碰撞网格。

- 引擎版本：**Unreal Engine 5.8**
- 插件模块：`RealtimeVoxelContour`（Runtime，依赖 `ProceduralMeshComponent`）
- 纯 C++ 实现，无二进制资源依赖（Demo 内容除外）

## 特性

- `UVoxelContourVolume`：DataAsset 存储体数据——`Dimensions`、`Origin`、`CellSize`、`SignedDistance`（负值在实体内部）、`HermiteEdges`（线性采样索引 + 边轴 + 法线）。
- `ARealtimeVoxelSculpture`：把体数据切成 **16³ 的块**，每块独立生成 `ProceduralMeshComponent`；渲染与碰撞使用分离的组件，支持异步并行构建。
- 运行时 `CarveAt(WorldPosition)` 做球形挖除：只把受影响的块标记为脏块（含梯度模板和边的相邻块），后台线程重建，主线程提交网格。
- 内置演示相机、贴花光标（Stencil）、统计信息：`LastFieldEditMs`、`LastMeshSubmitMs`、`LastWorkerMs`、`LastRebuiltChunkCount`。
- 内置演示输入：**鼠标左键挖洞、R 键重置**（`bEnableDemoInput`）。

## 仓库结构

```
RealtimeVoxelContourDemo.uproject   # 最简 Demo 工程（UE 5.8，可直接打开）
Config/                             # 工程配置（默认关卡、渲染设置）
Content/VoxelDemo/                  # 三个 Demo 关卡与资产（体数据、蓝图、材质）
Content/Singapore_Canal/            # 狮子雕像网格/材质/贴图（免费资产，见下）
Content/LevelPrototyping/           # M_FlatCol 材质
Source/RealtimeVoxelContourDemo/    # Demo 的空游戏模块（让工程可编译）
Plugins/RealtimeVoxelContour/       # 插件本体，可直接复制到任意工程
└── Source/RealtimeVoxelContour/
```

## 三个 Demo 关卡

| 关卡 | 内容 |
| --- | --- |
| `L_VoxelLion` | 体素狮子（`BP_VoxelLion`），可实时雕刻 |
| `L_DualContourLion` | 对偶轮廓狮子：直接放置 `ARealtimeVoxelSculpture`，使用 `DA_DualContourLion` 体数据，并摆放 `SM_LionStatue_01` 作对照 |
| `L_VoxelDestruction` | 体素破坏：`BP_VoxelWall` 可破坏墙体 + `MI_Backstop` 背板 |

**操作**：鼠标左键在模型上挖洞，`R` 键恢复原始体数据。

## 快速开始

1. 用 **UE 5.8** 打开 `RealtimeVoxelContourDemo.uproject`，按提示编译（或先运行 Build.bat 编译 Editor 目标）。
2. 打开 `Content/VoxelDemo` 下的任一关卡，直接 PIE。
3. 想在别的工程使用插件：把 `Plugins/RealtimeVoxelContour` 复制过去并在 `.uproject` 启用即可（`ProceduralMeshComponent` 会自动作为插件依赖启用）。

## 用法

### 在关卡中使用

1. 准备一个 `UVoxelContourVolume` 资产（SDF 体数据）。
2. 在场景中放置 `ARealtimeVoxelSculpture`（或继承它的蓝图，如 `BP_VoxelLion`）。
3. 设置：
   - `Volume`：体数据资产
   - `SurfaceMaterial`：表面材质
   - `BrushRadius`：挖除球半径（默认 52 cm）
   - `bEnableDemoInput`：是否启用内置的左键挖洞 / R 重置

### 蓝图 / C++ API

```cpp
// 在世界坐标处挖一个球
bool bCarved = Sculpture->CarveAt(WorldPosition);

// 恢复原始体数据
Sculpture->ResetVolume();

// 是否有网格还在后台构建
bool bPending = Sculpture->IsMeshUpdatePending();
```

`CarveAt` 是 BlueprintCallable，蓝图里同样可以直接调用；配合子弹命中点、鼠标射线即可实现射击/挖掘玩法。

## 工作原理

1. **体数据**：`UVoxelContourVolume` 保存规则网格上的 SDF 采样与每个采样边上的一点法线（Hermite 数据）。
2. **分块**：体数据按 16³ 采样切块，每块独立做对偶轮廓生成（每个活跃单元格产出一个顶点，位置由 Hermite 边和 SDF 插值决定）。
3. **异步**：修改 SDF 后只把受影响的块加入待建队列，后台线程并行生成 `FChunkMesh`，游戏线程提交到对应的 `ProceduralMeshComponent`。
4. **碰撞**：渲染块与碰撞块分离，碰撞块用 `CreateSceneProxy` 返回空的子类（`UVoxelContourCollisionComponent`），避免异步替换 BodySetup 时渲染代理持有失效指针。

## 关于资产

- 狮子雕像网格 `SM_LionStatue_01` 及其材质、贴图（`Singapore_Canal` 目录）为**免费资产**，仅用于演示对照。
- `DA_DualContourLion` 是由该雕像网格烘焙出的 SDF 体数据（约 6 MB），供插件直接雕刻使用。
- 工程里的 `LevelPrototyping/M_FlatCol` 为引擎模板自带材质。

## 已知限制

- 体数据每轴尺寸限制在 **4 ~ 512**，过大（如 512³ ≈ 1.34 亿采样）会占用大量内存。
- `CellSize` 越小模型越精细，但体数据、生成时间和内存都会显著增加。
- 碰撞块只提供碰撞，不参与渲染（渲染由独立的渲染块负责）。
- 插件本身未声明许可证；如需开源分发请补充 `LICENSE` 文件。
