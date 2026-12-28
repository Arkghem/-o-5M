# o5m showcase · 产品级渲染样例

> 基于 Phase 5 应用层（`O5MApplication` + `O5MDeferredRenderer` / `O5MForwardPlusRenderer`）
> 搭建的独立 showcase 程序 `o5m_showcase`：两套全程序化大场景 + Poly Haven **CC0** HDRI /
> 材质 / 模型，完整 PBR 光照（太阳 + 阴影 + split-sum IBL + tile 剔除点光 + LTC 面光）、
> Deferred / Forward+ 双管线对照、HDRI 天空、Bloom + Khronos PBR Neutral 色调映射。
> **不修改 `apps/playground` 与 `shaders/playground/*` 的行为，不触碰用户学习 shader 的 TODO。**

![courtyard golden](renders/01_courtyard_golden.png)

---

## 1. 成品图（渲染图均为 2560×1440 PNG；对照/拼图为合成大图，位于 `showcase/renders/`）

| 文件 | 内容 | 管线 / 机位 |
|---|---|---|
| `01_courtyard_golden.png` | 黄昏金色光线下的拱廊市集广场（英雄图） | Deferred，太阳阴影，4K `qwantani_sunset_puresky` HDRI |
| `02_courtyard_night.png` | 同一广场的星空夜景：灯笼、串灯、路灯全部点亮 | Deferred，2K `qwantani_night_puresky` HDRI，抛光地面 |
| `03_gallery_hall.png` | 大理石画廊大厅：柱廊、拱形壁龛、吊灯、展品、绘画 | Deferred，2K `brown_photostudio_02` HDRI |
| `04_gallery_closeup.png` | 材质特写：黄铜瓶、大理石胸像、陶瓷、橡木桌、油灯 | Deferred，同场景 34° 镜头 |
| `05_forward_plus_courtyard_golden.png` | 与 01 完全相同的 shot / 机位 / 光照，Forward+ 管线 | Forward+（深度预通道 + tile 剔除 + 前向着色） |
| `06_compare_deferred_vs_forward.png` | 01 / 05 左右并排对照 + 数值差异 | 并排对照（mean abs diff **0.127/255**，RMSE **2.11**，仅 0.97% 像素差 >2 级） |
| `07_debug_gbuffer_grid.png` | 画廊 G-buffer 六个 debug 视图：depth / normal / albedo / material / emissive / tile-lights | Deferred debug 通道 |
| `08_debug_tile_lights_courtyard_night.png` | 夜景广场的 16×16 tile 光源计数热力图（蓝=0 → 红=32 盏上限） | Deferred debug 视图 `tile-lights` |

### 成品图预览

| | |
|---|---|
| ![golden](renders/01_courtyard_golden.png) | ![night](renders/02_courtyard_night.png) |
| ![hall](renders/03_gallery_hall.png) | ![closeup](renders/04_gallery_closeup.png) |
| ![forward+](renders/05_forward_plus_courtyard_golden.png) | ![compare](renders/06_compare_deferred_vs_forward.png) |
| ![gbuffer grid](renders/07_debug_gbuffer_grid.png) | ![tile lights](renders/08_debug_tile_lights_courtyard_night.png) |

---

## 2. 场景与规模

两套场景均由 `apps/showcase/ShowcaseScenes.cpp` 在加载期构建：程序化建筑（盒体 / 圆柱 /
带参数化拱洞的墙体网格 / 环形水池 / 柱身线脚）从 `O5MMeshResource::setGeometry` 直接上传，
Poly Haven GLB 模型由 `O5MModels` 导入并实例化到 ECS。

| 指标 | courtyard（广场） | gallery（画廊） |
|---|---|---|
| 自建实体（实例） | **1171**（+ 导入模型占位实体） | **283** |
| DrawItem 候选 / 当前机位可见 | **1309 / 918** | **296 / 229**（大厅机位），**296 / 95**（特写机位） |
| 点光源 | **111**（25 外廊灯笼 + 25 廊内灯笼 + 10 摊位灯笼 + 6 街灯 + 33 串灯 + 12 其它） | **30**（吊灯 9 + 工业吊灯 8 + 油灯/壁灯等 13） |
| 面光源（LTC） | **24**（10 摊位顶棚 + 14 廊内顶棚） | **18**（10 扇冷色天窗 + 8 盏暖色顶棚） |
| 材质表占用 | 44 / 128 | 42 / 128 |
| 顶点/索引 buffer 去重后 | 69 meshes | 63 meshes |
| HDRI / IBL | sky cube 2048(黄昏)/1024(夜)，预滤波 256×6 mips，irradiance 64，BRDF LUT 512 | sky cube 1024，预滤波 256×6 mips，irradiance 64，BRDF LUT 512 |
| 阴影 | 4096×4096 D32F 平行光阴影贴图 + 5×5 PCF | 无平行光（室内由天窗面光 + 吊灯点光 + IBL 照明） |

**courtyard**：三面 5m 开间拱廊（后 11 跨、左右各 7 跨）+ 砖砌回廊内墙 + 木梁顶；
中央大理石喷泉 + `gothic_statue` 铜像；10 个条纹遮阳棚市集摊位；木箱堆 / 橡木酒桶 /
陶瓷瓶 / 黄铜器 / 藤篮 / 陶罐 / 长凳 / 木凳 / 花槽 / 多肉植物散布在广场与廊内；
6 盏 `street_lamp_01` 街灯；三条横跨广场的悬链线串灯（每串 22 个发光灯泡）。
**gallery**：46×20×11m 大厅，14 根大理石柱 + 2 道额枋、12 根壁柱、10 扇发光天窗（带窗棂与
冷色面光）、11 根深色木梁、3 盏 `Chandelier_01` + 1 盏 `Chandelier_02`、8 盏工业吊灯、
10 幅挂画（`fancy_picture_frame_01` 自带画芯）、8 个侧廊展台、中轴红毯 + 描金边，以及
`marble_bust_01` / `brass_vase_01–04` / `ceramic_vase_01–04` / `antique_ceramic_vase_01` /
`horse_statue_01` / `GothicCabinet_01` / `ArmChair_01` / `vintage_oil_lamp` 等展品与家具。

> 所有数量来自 `o5m_showcase` 启动日志与 `[draw]` 统计（`--frames 12 --capture ...`），
> 可在复现时直接核对。

---

## 3. 渲染管线

新增 shader 全部在 `shaders/showcase/`，不改动 `shaders/playground/*` 与
`shaders/pbr/pbr_lighting.frag`、`pbr_point_lights.frag`、`gbuffer_read.glsl` 等学习 TODO。

### 3.1 Pass 顺序（`--dump-graph` 实测）

**Deferred（11 pass，全部调度）：**
```
showcase-shadow → gbuffer → lighting-global → tile-depth → tile-cull → lighting-points
  → bloom-down → bloom-h → bloom-v → post → tonemap
```
**Forward+（10 pass，全部调度，无阴影时；有阴影时再加 `showcase-shadow`）：**
```
depth-prepass → tile-depth → tile-cull → forward-opaque → sky
  → bloom-down → bloom-h → bloom-v → post → tonemap
```

### 3.2 关键实现

- **Showcase G-buffer（`showcase/gbuffer.frag` + `geometry.vert`）**：四通道全部 16F
  （`gAlbedo`、`gNormal`=normal×0.5+0.5、`gMaterial`=(metallic, roughness, ao)、`gEmissive`）
  + D32S8 深度。法线贴图用**屏幕空间导数余切标架**（不依赖 glTF TANGENT，缺切线的模型同样
  正确；OpenGL 法线贴图的 +Y 对应 glTF v-down UV 的 -∂P/∂v，已取反），支持
  `normalScale`、`occlusionStrength`、`alphaMode MASK` 裁剪、emissive 强度。
- **HDRI IBL**：`O5MIBLBaker` 新增 `equirectHdrPath` / `equirectScale` / `equirectMaxRadiance`
  / `skyYaw`——运行时用 stb_image 读 `.hdr`（线性浮点），CPU 归一化曝光并截断太阳峰值，
  转 RGBA16F 上传，跳过程序化天空；`equirect_to_cube.glsl` 增加 yaw 旋转（可让 HDRI 太阳方位
  与画面/日照对齐）。后续 irradiance / GGX prefiltered / BRDF LUT 沿用原有链路。
- **Deferred 光照**：
  - `lighting-global`：天空（depth==1 采样 sky cube）、太阳直射（**5×5 PCF 阴影**）、
    split-sum IBL 漫反射 + 镜面反射（`F0*LUT.x + LUT.y`，BRDF LUT 轴为
    `(roughness, acos(NdotV)/(π/2))`）、emissive。
  - `tile-depth` / `tile-cull`（框架既有 tile 剔除）→ `lighting-points`：点光用
    平方反比 + 平滑 range 窗（与 cull 半径一致，边界连续归零）；矩形面光用 **LTC**
    （`pbr/ltc.glsl` + `pbr/area_light.glsl`，LUT 在 set 1 b8/b9）；点/面光都在 tile 列表里
    真实读取（`tileLightCount/List`、`tileAreaLightCount/List`），上限 32 盏/tile。
- **Forward+（`showcase/forward.frag`、`sky.frag`）**：深度预通道 + 同一套 tile 剔除；
  不透明 pass 先比深度（框架既有 shader 内深度测试），随后用**同一套材质解码 + 同一组
  `accumulatePointLight` / `accumulateAreaLight` / `evaluateIBL` / 阴影函数**逐像素着色，
  直接消费 set 3 的 tile 列表（b4–b7）与 LTC LUT（b8/b9，通过 `pbr/ltc.glsl` 的
  `O5M_LTC_SET` 宏绑定到 set 3）；`sky` pass 填天空。两条管线共用同一几何顶点 shader、
  材质表与光照数学，所以同机位画面逐像素接近（见 06 对照图）。
- **太阳阴影（应用层 pass）**：`apps/showcase/main.cpp` 在 `app.targets()` 创建固定
  4096² D32F 深度附件，在 `onBuildGraph` 里用自建 depth-only pipeline
  （`showcase/shadow.vert`，push constant = lightVP + model，128B）把本帧 draw list
  渲染进阴影图；Deferred / Forward+ 的渲染器通过 desc 的 `shadowTarget` 在光照 pass
  声明 `read(shadowMap, Sampled)`，RenderGraph 自动把阴影 pass 排到最前，帧全局
  set 0 b2 绑定阴影采样视图。光源空间矩阵 CPU 端用 `glm::lookAt * glm::ortho`
  （零到一深度），GLSL 端同式重建，常量集中在 `ShowcaseScenes.h` / `shading_common.glsl`。
- **HDRI 天空**：`lighting-global`（depth≥1）与 Forward+ 的 `sky` pass 沿相机射线采样
  sky cube；天空亮度与场景曝光在同一单位下（HDRI 预乘 scale），太阳/月光方向与 HDRI
  的 yaw 对齐。
- **后处理**：`bloom_prefilter.comp`（4×4 块下采样 + 软阈值 1.15 + 权重抑制 firefly）→
  `bloom_blur_h/v.comp`（13-tap 可分离高斯，σ≈2.4 quarter-texel，覆盖 ±24 屏幕像素）→
  `post.frag`（`hdr + 0.62 × bloom`）→ 现有 `fullscreen/tonemap.frag`（Khronos PBR Neutral，
  未改动）。**没有 tint / vignette / 对比度 grade**；曝光通过 HDRI scale 与灯光强度归一化。
- **Debug 视图（`showcase/debug.frag`）**：depth / normal / albedo / material / emissive /
  tile-lights（16×16 tile 光源计数热力图 + 细网格线）。

---

## 4. 构建与一键复现

```bash
# 1. 配置并构建（只在已有 build/ 基础上增量的情况下只需第二条）
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target o5m_showcase -j

# 2. 一键生成 showcase/renders/ 下全部 8 张成品图（约 1.5 分钟，含 8 次进程启动）
./showcase/render.sh
# 已有可执行文件时可跳过脚本里的 cmake 构建：
O5M_SKIP_BUILD=1 ./showcase/render.sh
```

`render.sh` 需要：GLFW 窗口环境（本机 1280×720 逻辑窗口在 Retina 屏上得到 2560×1440 帧缓冲）、
`o5m_showcase`，PPM→PNG 用 `sips`（macOS）或 ImageMagick / Pillow；两张拼图
（Deferred vs Forward+ 对照、G-buffer 六视图拼图）需要 Python 3 + Pillow。渲染完成会打印每张图
的场景统计、draw 统计与耗时，并检查日志中无 `Validation Error` / `[FAIL]`。

### 单独运行 / 交互模式

```bash
./build/o5m_showcase --list-shots                 # 列出 4 个 shot
./build/o5m_showcase --shot courtyard_golden      # 交互窗口：WASD/鼠标，1/2 切管线，Tab 切 debug，ESC 退出
./build/o5m_showcase --shot gallery_hall --renderer 2          # Forward+
./build/o5m_showcase --shot courtyard_night --capture out.ppm  # 回读屏幕 → PPM（默认第 8 帧，共 12 帧）
./build/o5m_showcase --shot gallery_hall --debug tile-lights --capture tiles.ppm
./build/o5m_showcase --shot courtyard_golden --frames 2 --dump-graph
./build/o5m_showcase --shot courtyard_night --frames 120 --alternate-renderers 25 --rebuild-every 40
# 其它公共参数：--frames N, --capture-frame N, --capture-target screen|fx:post|gAlbedo|..., --cycle-debug N
```

回读的捕获默认是 `screen`（LDR sRGB 目标，即屏幕最终像素）；`--capture-target hdrFinal`
等可拿到线性 HDR 帧缓冲（脚本写 PPM 时对 16F 做裁剪 + gamma 2.2）。

### 资产获取（可选，仓库已包含打包好的资产）

```bash
python3 showcase/scripts/fetch_assets.py --cache-dir /tmp/o5m-showcase-cache
```
从 Poly Haven 公共 API 下载选定的 CC0 HDRI（`.hdr`）、PBR 贴图（`diff` / `nor_gl` / `arm`）
与 glTF 模型包，把 glTF + bin + 贴图打包为自包含 `.glb` 写入 `assets/showcase/models/`，
并重新生成 `assets/showcase/ASSETS.md`。原始下载缓存在仓库外，不留下压缩包/中间文件。

---

## 5. 性能统计

测试机：**Apple M5 / 24 GB / macOS（MoltenVK）**，分辨率 **2560×1440**，validation 层开启且
启用 **synchronization validation**，swapchain `FIFO` 呈现模式（60 Hz 上限），每项取
`--frames 120` 的平均值（脚本 `--frames 12` 单次出图约 15–19 ms/帧，含首帧预热）：

| shot | 管线 | 平均帧时间 | 帧率 |
|---|---|---|---|
| courtyard_golden（1309 draw items，111 点光，24 面光，4096² 阴影） | Deferred | 16.52 ms | 60.5 fps |
| courtyard_golden | Forward+ | 16.65 ms | 60.1 fps |
| courtyard_night（同场景，夜景 + 串灯） | Deferred | 16.63 ms | 60.1 fps |
| courtyard_night | Forward+ | 16.53 ms | 60.5 fps |
| gallery_hall（296 draw items，30 点光，18 面光） | Deferred | 16.64 ms | 60.1 fps |
| gallery_hall | Forward+ | 16.66 ms | 60.0 fps |

两条管线、两套场景均稳定跑满 60 Hz（受 FIFO 限制，实际帧时间接近 16.6 ms）。进程启动到
首帧约 8–10 秒：主要是 20+ 个 GLB 的贴图解码 / mip 生成 + HDRI 烘焙（2048 cube、256×6
prefiltered、512 samples）与 1000+ 实体的构建。`--frames 120 --alternate-renderers 25
--rebuild-every 40`（含 4 次 swapchain 重建、9 次管线切换）以及 `--cycle-debug 30`
压力运行均零 validation error、退出码 0。

---

## 6. 资产来源与许可

全部使用**全新下载的 Poly Haven CC0 1.0 资产**，逐文件清单（文件名、来源 URL、作者、
许可、体积）见 [`assets/showcase/ASSETS.md`](../assets/showcase/ASSETS.md)：

- **3 张 HDRI**：`qwantani_sunset_puresky` 4K、`qwantani_night_puresky` 2K、
  `brown_photostudio_02` 2K（作者 Greg Zaal / Jarod Guest / Sergej Majboroda）
- **9 套 PBR 贴图**（2K/1K JPG：diff + nor_gl + arm）：`precast_stone_paving`、`patterned_paving`、
  `plastered_wall_02`、`plastered_wall`、`castle_brick_02_red`、`marble_01`、
  `stone_wall_04`、`oak_wood_planks`、`brown_planks_03`
- **36 个 glTF 模型**（1K/2K 贴图，已打包为 GLB）：木箱、酒桶、木桌、长凳、木凳、花槽、
  多肉、藤篮、陶瓷/黄铜器皿、木灯笼、吊灯、街灯、哥特铜像、大理石胸像、油画框、油灯、
  工业吊灯、马雕像、柜子、扶手椅等
- 合计 `assets/showcase/` 约 **139 MiB**（清单十进制 145.1 MB：HDRI 28 MB + 贴图 50 MB +
  模型 61 MB）。

合规：Poly Haven 资产均为 CC0，无需署名（清单保留作者/来源以便追溯）；全部从公开直链下载，
未绕过登录/付费。仓库原有的 `assets/models/DamagedHelmet.glb` 为 **CC BY-NC**，**未**被
showcase 场景或任何成品图使用。LTC LUT 来自仓库既有 `assets/ltc/`（BSD-3-Clause, selfshadow/ltc_code）。

---

## 7. 对框架的最小改动（均已回归验证）

为了让 showcase 在**不触碰用户学习 shader** 的前提下完成拟真渲染，对 `core/` 与少量公用
shader 做了以下小而通用的修改（`apps/playground`、`shaders/playground/*`、`shaders/pbr` 的
用户 TODO、`docs/`、RenderGraph 核心均未改动）：

| 文件 | 改动 | 原因 |
|---|---|---|
| `core/Inc/Renderer/O5MMaterialTable.h`, `shaders/common/material.glsl` | 材质表容量 64 → 128（UBO 8 KB） | showcase 场景有 40+ 材质 |
| `core/Inc/RHI/O5MDevice.h`, `core/Src/RHI/O5MDevice.cpp`, `core/Src/Resources/O5MTextureResource.cpp` | 新增 `copyBufferToImageMips`；纹理加载时在 CPU 生成完整 mip 链（盒式滤波，sRGB 在线性空间平均） | 大量重复/远处贴图需要 mipmap 才不闪烁、保持干净 |
| `core/Inc/Scene/O5MCameraComponent.h/.cpp` | 新增 `setPose(position, yaw, pitch)` / `lookAt(eye, target)` | 无人值守出图/多机位 |
| `core/Inc/Renderer/O5MIBLBaker.h`, `core/Src/Renderer/O5MIBLBaker.cpp`, `shaders/fullscreen/equirect_to_cube.glsl` | `Config` 新增 `equirectHdrPath / equirectScale / equirectMaxRadiance / skyYaw`；HDRI 读入、曝光缩放/截断、RGBA16F 上传并导入烘焙图；cube 转换增加 yaw push constant | 用真实 HDRI 替代程序化天空 |
| `core/Inc/Renderer/O5MFrameGlobals.h/.cpp` | set 0 增加 b2 `ShadowMap`（默认 1×1 白色 dummy）+ `bindShadowMap(view)` | 光照 shader 可采样太阳阴影图 |
| `core/Inc/Renderer/O5MRenderFrame.h`, `O5MApplication.cpp`, `O5MDeferredRenderer.h/.cpp`, `O5MForwardPlusRenderer.h/.cpp` | `O5MRenderKit::appTargets`；渲染器 desc 增加 `shadowTarget`，有值时在光照 pass 声明采样读取（图排序自动把 app 的阴影 pass 排前） | 应用层阴影 pass 与光照 pass 的正确依赖/屏障 |
| `core/Inc/Renderer/O5MLightCulling.h`, `O5MTileLightCulling.h/.cpp` | `Init::lightingFrag` 可配置 lighting-points 片元 shader；`LightCullingInputViews::material` + set 1 b10 绑定 G-buffer 材质通道；`areaLutBindings/writeAreaLutSet` 把 LTC LUT 暴露进 Forward+ set 3 b8/b9 | showcase 用自己的光照 shader；Forward+ 需要 LTC 面光与材质粗糙度 |
| `core/Src/Renderer/O5MForwardPlusRenderer.cpp` | forward-opaque 额外 import/声明 irradiance/prefiltered/BRDF LUT 的采样读 | 修复 bug：Forward+ 独跑时烘焙产物停留在 bake 时的 `GENERAL` layout，与 set 0 描述符声明的 `SHADER_READ_ONLY` 不符（validation `VUID-vkCmdDraw-None-09600`） |
| `shaders/pbr/ltc.glsl` | 增加 `O5M_LTC_SET` 宏（默认 1，Forward+ 定义 3） | 同一份 LTC 代码服务 set 1 与 set 3 |

新增文件：
- `apps/showcase/main.cpp`、`ShowcaseAssets.h/.cpp`、`ShowcaseScenes.h/.cpp`；根 `CMakeLists.txt` 增加 `o5m_showcase` 目标
- `shaders/showcase/`：`geometry.vert`、`gbuffer.frag`、`material_decode.glsl`、`shading_common.glsl`、
  `lighting_global.frag`、`lighting_points.frag`、`forward.frag`、`sky.frag`、`shadow.vert`、
  `bloom_prefilter.comp`、`bloom_blur.glsl`、`bloom_blur_h.comp`、`bloom_blur_v.comp`、`post.frag`、`debug.frag`
- `showcase/README.md`、`showcase/render.sh`、`showcase/scripts/fetch_assets.py`、`showcase/renders/*.png`
- `assets/showcase/`（HDRI / textures / models / `ASSETS.md`）

---

## 8. 验证结果

| 项目 | 结果 |
|---|---|
| `cmake --build build`（全部 target） | 通过 |
| `./build/rhi_verify` | 退出码 0（RenderGraph 全链路 PASS） |
| `ctest --test-dir build --output-on-failure` | 3/3 通过（resmgr_cycle / rendergraph / ecs） |
| `./build/o5m_playground --renderer 1/2 --frames 30 --capture ...` | 退出码 0，validation error 0 |
| `./build/o5m_playground --frames 130 --alternate-renderers 30 --rebuild-every 45` | 退出码 0，validation error 0 |
| `o5m_showcase` 4 个 shot + Forward+ + debug 视图（`render.sh`） | 全部退出码 0，validation/sync validation error 0 |
| `o5m_showcase --shot courtyard_night --frames 120 --alternate-renderers 25 --rebuild-every 40` | 退出码 0，validation error 0 |
| `o5m_showcase --shot gallery_hall --frames 120 --alternate-renderers 25 --rebuild-every 40 --cycle-debug 30` | 退出码 0，validation error 0 |
| `--dump-graph` | Deferred 11/11、Forward+ 10/10 pass 全部调度；阴影 pass 排在光照 pass 之前 |
| Deferred vs Forward+ 同机位 | mean abs diff 0.127/255，RMSE 2.11，>2 级像素 0.97%（集中在高光与边缘） |

---

## 9. 已知限制与后续方向

- **无抗锯齿**：`O5MPipeline` 固定 sample count 1，没有 MSAA / TAA / FXAA；细边缘（百叶窗、
  串灯电线、柱轮廓）在 100% 放大时有锯齿。
- **阴影只有单级太阳/月光正交阴影**（4096²，覆盖 92m × 92m，约 2.2cm/texel，5×5 PCF）；
  没有级联、没有点光/面光阴影；室内展品与吊灯下没有真实接触阴影（依赖贴图 AO / 法线细节），
  大型场景局部若超出 92m 阴影范围会退回无阴影。
- **局部光照阴影缺失**：拱廊与摊位内部由点光/面光照明，但没有 shadow map，因此小物件在墙面上
  的影子不出现；面光 LTC 只有单面/双面与矩形形状（没有椭圆/盘形/管形面光）。
- **材质/资源限制**：材质表 128 槽；无硬件 instancing（每个实体一个 draw）；无
  alpha blend（灯笼玻璃按不透明材质渲染，仅提升 emissive）、无双面 pipeline/植被卡片、
  无顶点色；glTF 扩展（`KHR_materials_emissive_strength` / clearcoat / sheen / transmission /
  IOR / texture_transform）未导入；纹理统一 repeat + linear mip 采样。
- **Forward+ 是 shader 内深度测试**（框架既有设计，未做 depth-read-only attachment 的 early-Z
  路径），因此 overdraw 时仍跑 fragment shader；当前场景下 60fps 足够，但极端场景会比 Deferred 慢。
- **场景/资产**：程序化网格在运行时生成（无 LOD、无遮挡剔除，只有视锥裁剪）；加载期 8–10s
  主要耗在贴图 mip 生成与 HDRI 烘焙；为了仓库体积，HDRI 与模型贴图控制在 1K–4K。
- **后续可做**：SSAO + 接触阴影、级联阴影 / 点光阴影 atlas、alpha blend & 双面管线、
  材质扩展导入、硬件 instancing、4K 输出 / HDR 截图、SSR 或延迟反射、更多 HDRI 时段
  （蓝调/阴天）与更多机位。
