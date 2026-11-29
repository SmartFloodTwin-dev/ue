# Unreal Engine 專案操作 README

## 1. 專案簡介

本專案使用 Unreal Engine 建置嘉義縣民雄鄉智慧城市數位孿生淹水模擬平台，負責將地理資訊系統（GIS）與 PINN（Physics-Informed Neural Network）產生的淹水預測結果整合至 Unreal Engine，建立可視化的三維地形與動態水面。

目前 UE 模組主要負責：

1. 載入民雄鄉 DEM CSV 並建立地形 Mesh。
2. 監測 PINN GUI 的模擬輸出資料夾，偵測新的 prediction 結果。
3. 驗證連續產生的 frame CSV，並動態取得影格數量。
4. 根據 DEM 高程與 CSV 水深資料計算水面高度。
5. 使用 C++ Procedural Mesh 建立並分塊更新水面。
6. 使用獨立的 Unreal Engine Timer 輪詢結果與播放淹水動畫。
7. 保留 UE 透過 HTTP `/predict` 端點手動啟動模擬的功能。

### 1.1 開發環境

| 項目 | 版本 / 設定 |
|---|---|
| Unreal Engine | 5.8.3 |
| IDE | Visual Studio 2022 Community |
| 專案名稱 | MyProject |
| 程式語言 | C++ |
| 地理資料處理函式庫 | 專案含 GDAL 相依；目前 Actor 資料流程使用 CSV |
| 地理座標系統 | TWD97 / TM2 zone 121 |
| EPSG | EPSG:3826 |
| 地形資料 | 民雄 20 m DEM |
| 淹水預測資料 | PINN frame CSV |
| 水面生成方式 | Procedural Mesh Component |
| 自動同步方式 | 輪詢 GUI 輸出目錄 |
| API | `http://127.0.0.1:8765` |
| 動畫控制方式 | Unreal Engine Timer |

---

## 2. 開啟 Unreal Engine 專案

### 2.1 專案位置

目前專案路徑：

```text
C:\Users\jeff2\Documents\Unreal Projects\MyProject\
```

主要專案檔案：

```text
MyProject.uproject
```

### 2.2 開啟步驟

1. 開啟 Windows 檔案總管。
2. 前往 Unreal Engine 專案資料夾。
3. 找到 `MyProject.uproject`。
4. 雙擊專案檔案。
5. 等待 Unreal Engine 5.8.3 啟動。
6. 等待 Shader Compilation、資產載入及必要的初始化工作完成。
7. 確認 Unreal Editor 正常進入編輯畫面。

### 2.3 開啟專案時的注意事項

- 第一次開啟專案可能需要較長的 Shader Compilation 時間。
- 若出現 C++ 編譯提示，應確認 Visual Studio 2022 與 Unreal Engine 的開發環境正常。
- 如果 GDAL 相關程式碼無法編譯，應先確認 ThirdParty/GDAL 的 Include、Library 與 DLL 路徑。
- 修改 C++ Header 或 CPP 後，應重新編譯專案。

---

## 3. 建立新的 Level（New Map）

### 3.1 建立地圖

1. 開啟 Unreal Editor。
2. 點選上方選單：

   `File → New Level`

3. 選擇適合的 Level 類型。
4. 若要從空白場景開始建置，建議選擇 `Empty Level`。
5. 建立後確認目前 Level 已經切換至新的場景。

### 3.2 儲存 Level

1. 點選：

   `File → Save Current Level As`

2. 選擇專案的 `Content` 資料夾。
3. 輸入地圖名稱：

```text
Minxiong_Map
```

4. 儲存。

建議專案結構：

```text
MyProject/
├── Config/
├── Content/
│   ├── Maps/
│   │   └── Minxiong_Map.umap
│   ├── Materials/
│   ├── Meshes/
│   ├── Textures/
│   └── ...
├── Source/
│   └── MyProject/
├── ThirdParty/
│   └── GDAL/
└── MyProject.uproject
```

上述為建議整理方式，實際資料夾應依目前專案資產配置調整。

### 3.3 儲存注意事項

- 建立新 Level 後應立即儲存。
- 每次新增 Actor、調整場景或修改資產後，應適時儲存。
- 若更換 Level，應確認目前操作的地圖是否正確。
- 不要將尚未儲存的場景當成正式版本。

---

## 4. Unreal Editor 主要操作介面

Unreal Editor 主要分成以下幾個區域：

| 介面 | 功能 |
|---|---|
| Viewport | 顯示與編輯三維場景 |
| World Outliner | 管理目前 Level 中的 Actor |
| Details | 查看與修改選取 Actor 的屬性 |
| Content Drawer | 管理專案中的資產 |
| Toolbar | 提供 Play、Build、Save 等操作 |
| Output Log | 查看程式執行訊息、錯誤與除錯資訊 |
| Components | 查看 Actor 所包含的元件 |

### 4.1 World Outliner

World Outliner 位於 Unreal Editor 右側，用來管理目前 Level 中的所有 Actor。

目前場景建議依照以下架構整理：

```text
Minxiong_Map
│
├── GeoTIFFReaderActor
│   └── WaterMesh
│
├── DirectionalLight
├── SkyLight
├── SkyAtmosphere
├── SkySphere / SkyDome（若有使用）
├── ExponentialHeightFog（若有使用）
└── 其他場景物件
```

注意：

1. `GeoTIFFReaderActor` 是負責載入 DEM CSV、同步 PINN frame CSV 與產生水面的主要 Actor。
2. `WaterMesh` 是掛在 `GeoTIFFReaderActor` 上的 Procedural Mesh Component。
3. 其他水面區塊會透過 C++ 動態建立為額外的 Procedural Mesh Component。
4. 動態建立的 Chunk 是 Actor 的 Components，不是獨立的 Level Actor，因此不一定會以獨立項目出現在 World Outliner。
5. DirectionalLight、SkyLight 等是場景照明與環境元件，並非淹水計算必要元件。

若場景中尚未建立地形、照明或其他物件，Outliner 不一定會包含以上所有項目。

### 4.2 GeoTIFFReaderActor 的建立方式

若場景中尚未放入 GeoTIFFReaderActor：

1. 開啟 Content Drawer。
2. 找到專案的 C++ Class。
3. 搜尋 `GeoTIFFReaderActor`。
4. 將 Actor 拖曳至 Viewport。
5. 確認 World Outliner 出現 `GeoTIFFReaderActor`。
6. 點選該 Actor，檢查右側 Details 面板。

若沒有看到該 C++ Class，應先確認專案是否成功編譯。

### 4.3 Components 面板

選取 `GeoTIFFReaderActor` 後，應可在 Components 區域看到：

| Component | 說明 |
|---|---|
| DefaultSceneRoot 或實際 Root Component | Actor 的根元件，依 Constructor 設定而定 |
| WaterMesh | 第一個水面 Mesh Chunk |

其他 Chunk 會在執行時依據 Raster 尺寸動態建立。

---

## 5. Content Drawer 與資產管理

Content Drawer 用來管理 Unreal Engine 專案中的資產。

開啟方式：

1. 點選 Unreal Editor 左下角的 `Content Drawer`。
2. 或使用快捷鍵 `Ctrl + Space`。
3. 在 Content Drawer 中瀏覽專案的 Content 資料夾。

### 5.1 民雄邊界資產

在 Content Drawer 中找到：

```text
民雄邊界
```

確認該資產可以正常開啟或顯示。

民雄邊界主要用途：

- 作為民雄鄉地理範圍參考。
- 確認地形資料涵蓋範圍。
- 協助判斷淹水預測結果的空間位置。
- 作為後續道路、建築物及其他 GIS 圖層整合的參考。

注意：民雄邊界資產的實際匯入格式及顯示方式，依 Content Drawer 中的資產類型而定。

### 5.2 建議資產分類

```text
Content/
│
├── Maps/
│   └── Minxiong_Map
│
├── Materials/
│   └── WaterMaterial
│
├── Meshes/
│
├── Textures/
│
├── Blueprints/
│
└── ...
```

以上是建議分類，實際資產名稱以專案目前內容為準。

---

## 6. 民雄鄉地理資料

### 6.1 地理資料設定

| 項目 | 設定 |
|---|---|
| 行政區域 | 嘉義縣民雄鄉 |
| 座標系統 | TWD97 / TM2 zone 121 |
| EPSG | EPSG:3826 |
| DEM 解析度 | 20 m |
| DEM 格式 | CSV |
| 淹水資料格式 | CSV |
| 水深資料型態 | Float32 |
| DEM 資料型態 | Float32 |

### 6.2 DEM 地形資料

目前使用的 DEM CSV：

```text
C:\Users\jeff2\processing\Minxiong_DEM_Clipped.csv
```

Raster 資訊：

| 項目 | 數值 |
|---|---|
| Raster Width | 741 |
| Raster Height | 480 |
| Pixel Size X | 20 m |
| Pixel Size Y | -20 m |
| 有效像素 | 212239 |
| 座標系統 | EPSG:3826 |

DEM 用來提供每個水面像素對應的地形高程。

水面高度計算方式：

```text
Water Surface Elevation
    = Terrain Elevation + Water Depth
```

UE 使用公分作為一般世界座標的距離單位，因此轉換為：

```cpp
const float WaterSurfaceZ =
    (TerrainElevation + WaterDepth) * 100.0f;
```

其中：

- `TerrainElevation`：DEM 取得的地形高程，單位為公尺。
- `WaterDepth`：PINN 預測的水深，單位為公尺。
- `WaterSurfaceZ`：Unreal Engine 中的水面 Z 座標，單位為公分。

### 6.3 水深資料與 DEM 的空間對應

水深 CSV Raster：

```text
741 × 480
```

DEM CSV：

```text
741 × 480
```

CSV 影格包含 `row`、`col`、`x_m`、`y_m` 和 `depth_m` 欄位。水深以世界座標定位，程式使用 DEM 雙線性內插取得對應高程。

目前已實作：

```cpp
SampleTerrainBilinear(
    WorldX,
    WorldY,
    OutElevation
);
```

此函式用 CSV 中的 `x_m`、`y_m` 座標取得對應地形高程。

---

## 7. GDAL 第三方函式庫設定

本節記錄專案內既有的 GDAL/GeoTIFF 相依與舊資料流程。`GeoTIFFReaderActor` 目前的 DEM 與 PINN 動畫主要使用 CSV；一般 GUI 自動同步不需要讀取 GeoTIFF。

### 7.1 GDAL 安裝來源

目前使用 OSGeo4W 安裝的 GDAL。

原始安裝路徑：

```text
C:\OSGeo4W\
```

主要檔案：

| 項目 | 路徑 |
|---|---|
| Include | C:\OSGeo4W\include |
| Library | C:\OSGeo4W\lib\gdal.lib |
| DLL | C:\OSGeo4W\bin\gdal313.dll |
| GDAL Data | C:\OSGeo4W\apps\gdal\share\gdal |
| PROJ Data | C:\OSGeo4W\share\proj |

### 7.2 專案內 ThirdParty/GDAL

目前專案已整理 GDAL 相關檔案：

```text
MyProject/
└── ThirdParty/
    └── GDAL/
        ├── include/
        ├── lib/
        │   └── gdal.lib
        ├── bin/
        │   ├── gdal313.dll
        │   └── 其他相依 DLL
        └── data/
            ├── gdal/
            └── proj/
                └── proj.db
```

用途：

- `include`：提供 C++ 編譯時使用的 GDAL 標頭檔。
- `lib`：提供連結器使用的 GDAL Library。
- `bin`：提供程式執行時所需的 DLL。
- `data/gdal`：提供 GDAL 相關資料。
- `data/proj`：提供 PROJ 座標轉換資料。

### 7.3 GDAL 在程式中的使用

主要標頭檔：

```cpp
#include "gdal.h"
#include "gdal_priv.h"
```

註冊 GDAL：

```cpp
GDALAllRegister();
```

開啟 GeoTIFF：

```cpp
GDALDatasetH Dataset =
    GDALOpen(FilePathUTF8, GA_ReadOnly);
```

取得 Raster Band：

```cpp
GDALRasterBandH Band =
    GDALGetRasterBand(Dataset, 1);
```

讀取 Raster：

```cpp
GDALRasterIO(
    Band,
    GF_Read,
    0, 0,
    RasterWidth,
    RasterHeight,
    RasterData.GetData(),
    RasterWidth,
    RasterHeight,
    GDT_Float32,
    0, 0
);
```

關閉 Dataset：

```cpp
GDALClose(Dataset);
```

注意：若要在其他電腦執行專案，必須確認 GDAL DLL、相依 DLL 與資料目錄都能正常載入，不能只複製 `gdal.lib`。

---

## 8. Water 模組架構

目前 Water 模組以 C++ 自行實作，不依賴 Unreal Engine 內建 Water System 作為主要淹水資料來源。

### 8.1 主要 C++ 類別

主要類別：

```text
AGeoTIFFReaderActor
```

主要檔案：

```text
Source/
└── MyProject/
    ├── GeoTIFFReaderActor.h
    └── GeoTIFFReaderActor.cpp
```

主要功能：

| 函式 | 功能 |
|---|---|
| `BeginPlay()` | 載入 DEM、生成地形並啟動 PINN 資料夾監測 |
| `LoadTerrainCSV()` | 載入 DEM CSV |
| `LoadWaterCSV()` | 讀取指定的水深 frame CSV |
| `SampleTerrainBilinear()` | 使用雙線性內插取得地形高程 |
| `RasterCoordinateToLocalUE()` | 將 TWD97 座標與高程轉換為 UE 區域座標 |
| `GenerateWaterMesh()` | 建立指定 Raster 區域的水面 Mesh |
| `GenerateFullWaterMesh()` | 將整張 Raster 分塊並建立完整水面 |
| `ClearWaterMesh()` | 清除上一幀的水面 |
| `LoadAndGenerateFrame()` | 載入指定影格並重新生成水面 |
| `AdvanceToNextFrame()` | 切換至下一個動畫影格 |
| `LoadPredictionFiles()` | 驗證並設定 frame CSV 清單與動態影格數 |
| `StartFloodAnimation()` | 清除舊動畫 Timer，載入第 0 幀並播放 |
| `StartPrediction()` | 保留的手動 HTTP `/predict` 呼叫 |

### 8.2 WaterMesh

`WaterMesh` 是主要的 Procedural Mesh Component。

建立方式：

```cpp
CreateMeshSection(
    0,
    Vertices,
    Triangles,
    Normals,
    UV0,
    VertexColors,
    Tangents,
    false
);
```

主要用途：

- 儲存水面頂點。
- 儲存水面三角形索引。
- 建立動態水面幾何形狀。
- 指定水面材質。
- 更新不同時間點的水面。

### 8.3 WaterMeshChunks

由於水深 Raster 尺寸為 741 × 480，若一次建立完整 Mesh，會產生大量頂點與三角形。

因此目前採用分塊方式：

```cpp
const int32 ChunkSize = 100;
```

每個 Chunk 最多涵蓋：

```text
100 × 100 pixels
```

以目前 Raster 尺寸計算：

- 水平方向：8 個 Chunk。
- 垂直方向：5 個 Chunk。
- 總計：40 個 Chunk 區域。

最後一列與最後一行的 Chunk 會依剩餘 Raster 尺寸縮小。

Chunk 由 `GenerateWaterMesh()` 建立，並儲存在：

```cpp
TArray<TObjectPtr<UProceduralMeshComponent>>
    WaterMeshChunks;
```

這樣可以分區建立與清除水面。

### 8.4 水面像素篩選

目前水面生成時會排除：

```cpp
if (!std::isfinite(WaterDepth) || WaterDepth <= 0.001f)
{
    continue;
}
```

篩選條件：

1. 排除 NaN。
2. 排除 Infinity。
3. 排除小於或等於 0.001 m 的水深。
4. 只保留具有實際淹水深度的像素。

因此第 0 幀即使 Raster 有效像素存在，但水深全部為 0，仍不會建立水面。

### 8.5 水面三角形

每個有效像素會先建立對應頂點，再檢查相鄰四個像素是否都有效。

只有四個角點均存在時，才建立兩個三角形：

```cpp
Triangles.Add(TL);
Triangles.Add(BL);
Triangles.Add(TR);

Triangles.Add(TR);
Triangles.Add(BL);
Triangles.Add(BR);
```

這樣可以避免將無效像素或 NoData 區域連接成水面。

---

## 9. GeoTIFFReaderActor 的 Details 設定

選取 World Outliner 中的：

```text
GeoTIFFReaderActor
```

右側 Details 面板會顯示此 Actor 的可調整屬性。

目前主要分成以下分類：

1. Terrain Mesh
2. Flood Mesh
3. CSV
4. PINN API
5. PINN Sync
6. Flood Animation

實際顯示內容可能因 Unreal Engine 版本、C++ UPROPERTY 設定及 Actor 狀態而略有不同。

### 9.1 Flood Mesh

| 欄位 | 用途 |
|---|---|
| Water Mesh | 第一個水面 Procedural Mesh Component |
| Water Mesh Chunks | 儲存所有水面 Mesh Chunk |
| Water Material | 水面使用的材質 |

#### Water Material

目前使用：

```cpp
UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Flood Mesh")
UMaterialInterface* WaterMaterial;
```

用途：

- 指定水面的材質。
- 控制水面顏色。
- 控制透明度。
- 控制粗糙度與金屬度。
- 後續可增加水面視覺效果。

設定方式：

1. 選取 `GeoTIFFReaderActor`。
2. 展開 Details → Flood Mesh。
3. 找到 `Water Material`。
4. 點選材質欄位。
5. 選擇專案中的水面材質。

若尚未指定材質，程式不會自動套用專案自訂的 Water Material。

### 9.2 CSV 與地形資料

| 欄位 | 用途 |
|---|---|
| Terrain CSV Path | DEM CSV 路徑 |
| Raster Width / Raster Height | 目前水深影格網格尺寸 |
| Valid Pixel Count | 目前影格的有效格點數 |
| Min Depth / Max Depth / Mean Depth | 目前影格水深統計，單位為公尺 |
| bTerrainLoaded / bRasterLoaded | DEM / 水深影格是否成功載入 |

DEM 預設 CSV：

```text
C:/Users/jeff2/processing/Minxiong_DEM_Clipped.csv
```

DEM 於 BeginPlay 載入一次；播放不同 frame 時沿用已載入的地形資料。

### 9.3 PINN API

| 欄位 | 預設值 | 用途 |
|---|---|---|
| Prediction API URL | `http://127.0.0.1:8765/predict` | UE 手動呼叫 PINN API 的端點 |
| Rainfall Intensity | 40 mm/hr | 手動 API 模擬參數 |
| Rainfall Duration Hours | 1 | 手動 API 模擬參數 |
| Simulation Hours | 1 | 手動 API 模擬參數 |
| Interval Minutes | 30 | 手動 API 輸出間隔 |
| Prediction Status | Ready | 顯示 API 執行狀態 |

`StartPrediction()` 仍可由 Blueprint 呼叫，會以 HTTP POST 傳送 JSON 參數至 `/predict`。API 回傳完成結果後，UE 會使用回應中的 CSV 路徑載入影格。此手動 API 功能與 GUI 輸出資料夾自動監測是兩條獨立流程。

### 9.4 PINN Sync

| 欄位 | 預設值 | 用途 |
|---|---|---|
| User Predictions Root | `C:/Users/jeff2/Desktop/PINN/outputs/minxiong/user_predictions` | GUI prediction 資料夾的監測根目錄 |
| Prediction Poll Interval Seconds | 2.0 | 自動檢查間隔 |
| Enable Prediction Auto Sync | True | 啟用 / 停用 GUI 結果監測 |
| Auto Play New Prediction | True | 新結果載入後自動播放 |

UE 只監測 `prediction_*` 子資料夾及其中的 `frame_*.csv`。自動同步不會在 BeginPlay 呼叫 `/predict`，也不會修改 GUI 或 PINN 模型。

### 9.5 Flood Animation

| 欄位 | 預設值 | 用途 |
|---|---|---|
| Prediction Directory | 執行時更新 | 目前已載入的模擬資料夾 |
| Total Frame Count | 執行時動態更新 | 由連續的 frame CSV 數量決定 |
| Frame Interval Seconds | 1.0 | 水面動畫每幀切換間隔 |

影格從 `frame_000.csv` 開始，並依檔名連續排序；不固定假設影格數為 4 或 21。

---

## 10. PINN 淹水預測資料

### 10.1 GUI 輸出位置與格式

UE 自動同步監測以下目錄：

```text
C:\Users\jeff2\Desktop\PINN\outputs\minxiong\user_predictions
```

每次 GUI 模擬會建立新的 `prediction_*` 資料夾，例如：

```text
prediction_20261126_111224_a68cf7/
├── frame_000.csv
├── frame_001.csv
├── frame_002.csv
└── ...
```

影格數由實際連續 CSV 檔案數量決定，不固定為 4 幀或 21 幀。每個 frame CSV 使用目前水面載入流程所需的欄位：

```text
time_s,row,col,x_m,y_m,depth_m,u_m_s,v_m_s,speed_m_s
```

`depth_m` 是水深（公尺）；`x_m`、`y_m` 用於對應 DEM 網格。GUI 輸出資料夾無須提供 `prediction_summary.csv` 才能被監測。

### 10.2 UE 自動同步流程

1. BeginPlay 載入 DEM 並生成地形，不會自動呼叫 `/predict`，也不會自動讀取固定舊預測資料夾。
2. DEM 載入成功後，UE 每 2 秒掃描 `User Predictions Root` 下的 `prediction_*` 資料夾。
3. UE 依資料夾時間戳記優先、檔案系統修改時間輔助，選出最新且含 frame CSV 的結果。
4. 檢查 frame 檔名、檔案大小和修改時間；簽章連續 3 次輪詢相同後才進行完整驗證。
5. 驗證 CSV 欄位、檔案可讀性、frame 編號連續性、資料列及網格座標。
6. 通過驗證後更新 `Prediction Directory` 和動態 `Total Frame Count`，再載入新水面；自動播放開啟時會從第 0 幀播放。

檔案簽章連續穩定是保守的完成判斷，不是 PINN 完成的絕對保證。若輸出還在增加或修改，UE 會等待下一次檢查；驗證失敗時保留目前水面並重試。

### 10.3 UE 手動呼叫 PINN API

API 基底網址：

```text
http://127.0.0.1:8765
```

UE 的 `StartPrediction()` 會以 HTTP POST 呼叫 `/predict`，傳送降雨強度、持續時間、模擬時間及輸出間隔等參數。API 成功回傳完成狀態與 CSV 檔案清單後，UE 會透過既有 `LoadPredictionFiles()` 和 `StartFloodAnimation()` 載入結果。此功能仍保留供 Blueprint 手動操作；GUI 資料夾自動同步則不依賴 UE 再送出一次預測請求。

`/predict` 的 JSON request 欄位為 `rainfall_mm_hr`、`duration_hr`、`simulation_hours`、`interval_minutes` 和 `output_name`。UE 會檢查成功 response 的 `status`、`output_directory` 與 `files.csv`。測試 API 連線可在 PowerShell 執行：

```powershell
Invoke-RestMethod http://127.0.0.1:8765/health
```

模型模擬時間（CSV `time_s`）與 UE 的 `Frame Interval Seconds` 是不同設定：前者是預測時間，後者是畫面播放速度。

---

## 11. 動態水面動畫執行流程

GUI 自動同步與水面動畫使用不同的 Timer；檔案掃描不依賴 Tick。

### 11.1 初始化階段

執行順序：

1. 呼叫 `Super::BeginPlay()`。
2. 呼叫 `LoadTerrainCSV()` 載入 DEM。
3. 確認 DEM 成功載入，並依設定呼叫 `GenerateFullTerrainMesh()`。
4. 啟動 `PredictionPollingTimerHandle`；首次掃描延遲一個輪詢間隔（預設 2 秒）。
5. 不會在 BeginPlay 呼叫 `StartPrediction()`，也不會自動載入舊 `PredictionDirectory`。

### 11.2 新 GUI 結果同步

輪詢與驗證流程：

1. ThreadPool 掃描最新 `prediction_*` 資料夾並建立 frame 檔案簽章。
2. 等待同一資料夾的檔名、大小、修改時間與檔案數量連續 3 次一致。
3. 在背景執行緒驗證所有 frame CSV；背景工作不操作 UObject 或 Mesh。
4. 回到 Game Thread 後呼叫 `LoadPredictionFiles()` 更新目錄與影格數。
5. 呼叫既有載入與動畫流程更新水面；新結果載入前不清除舊水面。

### 11.3 影格播放與結束

載入新結果後，`StartFloodAnimation()` 先清除舊的 `AnimationTimerHandle`，載入第 0 幀，再依 `Frame Interval Seconds` 呼叫 `AdvanceToNextFrame()`。最後一幀完成後會清除動畫 Timer；影格總數由 CSV 檔案動態決定。

### 11.4 同步流程圖

```text
BeginPlay
    |
    v
LoadTerrainCSV
    |
    v
GenerateFullTerrainMesh
    |
    +---- DEM error ----> Stop
    |
    v
Start prediction polling timer
    |
    v
Find latest prediction_* folder
    |
    v
Frame signature stable for 3 polls?
    |
    +---- No ----> Wait and scan again
    |
    v
Validate CSV files in ThreadPool
    |
    v
Validation passed?
    |
    +---- No ----> Keep current water and retry
    |
    v
LoadPredictionFiles
    |
    v
StartFloodAnimation (optional)
    |
    v
AdvanceToNextFrame until last CSV
    |
    +---- Clear AnimationTimerHandle
```

---

## 12. 執行專案與測試

### 12.1 執行前檢查

確認以下項目：

- [ ] Unreal Engine 專案已成功開啟。
- [ ] World Outliner 中存在 `GeoTIFFReaderActor`。
- [ ] `Water Material` 已依需求指定。
- [ ] `Terrain CSV Path` 指向 DEM CSV。
- [ ] `User Predictions Root` 指向 GUI 輸出根目錄。
- [ ] `Enable Prediction Auto Sync` 為 True。
- [ ] `Prediction Poll Interval Seconds` 設定為 2.0。
- [ ] `Frame Interval Seconds` 設定為 1.0。
- [ ] GUI 輸出資料夾可由 UE 執行環境讀取。
- [ ] 若要從 UE 手動呼叫 `/predict`，PINN API 服務已啟動。

### 12.2 開始測試

1. 開啟包含 `GeoTIFFReaderActor` 的 Level。
2. 確認 Actor 的 `User Predictions Root` 及同步設定。
3. 點選 Toolbar 的 Play，確認地形正常顯示。
4. 啟動 PINN GUI，修改模擬參數並執行一次模擬。
5. 確認 GUI 在 `user_predictions` 下建立新的 `prediction_*` 資料夾及 frame CSV。
6. 開啟 Output Log，確認 UE 偵測資料夾、等待檔案穩定、驗證並載入結果。
7. 再執行一次不同參數的 GUI 模擬，確認新結果取代前一輪水面且動畫從第 0 幀播放。

若測試 UE 手動 API 操作，需在 PIE 中呼叫 Blueprint 暴露的 `StartPrediction()`；此操作會送出 `/predict`，與 GUI 資料夾自動同步不同。

### 12.3 Output Log

開啟方式：

```text
Window → Output Log
```

自動同步時會輸出類似以下訊息：

```text
[PINN Sync] Monitoring started
[PINN Sync] Scanning prediction directory
[PINN Sync] New prediction detected
[PINN Sync] Waiting for CSV completion
[PINN Sync] Prediction files stable
[PINN Sync] Validating CSV files
[PINN Sync] CSV validation passed
[PINN Sync] Loading new prediction
[PINN Sync] Prediction loaded successfully
[PINN Sync] Animation started
```

### 12.4 預期測試結果

| 測試項目 | 預期結果 |
|---|---|
| DEM 載入與地形 Mesh | 成功 |
| 無新 prediction | 地形及目前水面維持正常 |
| 新資料夾尚未穩定 | 等待，不載入 |
| CSV 驗證失敗 | 保留目前水面並等待重試 |
| 新 prediction 驗證成功 | 更新水面並依設定播放 |
| Frame 數量 | 依輸出 CSV 動態判斷 |
| 動畫最後一幀 | 停止動畫 Timer |
| 同一 prediction 重複輪詢 | 不重複載入 |

---

## 13. 常見問題與除錯

### 13.1 GUI prediction 沒有被偵測

檢查：

1. `Enable Prediction Auto Sync` 是否為 True。
2. `User Predictions Root` 是否指向正確的 `user_predictions` 資料夾。
3. 新資料夾名稱是否以 `prediction_` 開頭。
4. 是否有 `frame_000.csv` 及連續編號的 `frame_*.csv`。
5. frame CSV 是否仍在寫入；簽章需連續 3 次輪詢一致才會驗證。

PowerShell 檢查：

```powershell
Get-ChildItem `
"C:\Users\jeff2\Desktop\PINN\outputs\minxiong\user_predictions" `
-Directory -Filter "prediction_*"
```

若 Output Log 出現 CSV 驗證錯誤，確認欄位順序及格式為：

```text
time_s,row,col,x_m,y_m,depth_m,u_m_s,v_m_s,speed_m_s
```

### 13.2 UE 手動呼叫 API 失敗

UE 手動 `/predict` 功能需要 API 服務已啟動。確認本機服務可連線：

```text
http://127.0.0.1:8765/health
```

### 13.3 DEM 載入失敗

檢查：

```text
Terrain CSV Path
```

確認檔案：

```text
C:\Users\jeff2\processing\Minxiong_DEM_Clipped.csv
```

並確認 DEM CSV 格式及有效像素資料正確。

### 13.4 水面沒有出現

檢查：

1. `bRasterLoaded` 是否為 True。
2. `bTerrainLoaded` 是否為 True。
3. `ValidPixelCount` 是否大於 0。
4. `MaxDepth` 是否大於 0.001 m。
5. `Water Material` 是否正確指定。
6. `GenerateFullWaterMesh()` 是否正常執行。

注意：第 0 幀水深為 0，因此沒有水面是預期結果。

### 13.5 水面高度不正確

檢查：

- CSV 中的 `x_m`、`y_m` 欄位。
- DEM 與水深 CSV 的網格原點及像素大小。
- Raster 像素中心轉換。
- DEM 雙線性內插。
- 公尺轉換為 Unreal Engine 公分的計算。

水面高度：

```text
Water Surface Elevation
    = Terrain Elevation + Water Depth
```

### 13.6 水面沒有明顯變化

目前 PINN 輸出的最大水深約為 6.4 cm。

因此水面高度變化可能不明顯。

應先確認：

- Output Log 是否顯示影格依序切換。
- `MaxDepth` 是否隨影格改變。
- 水面 Mesh 是否重新生成。

不應直接修改 PINN 原始水深資料來增加視覺效果。

### 13.7 水面殘留

影格 CSV 成功載入後，程式才會呼叫 `ClearWaterMesh()` 清除舊水面。若新 CSV 載入失敗，舊水面會保留。檢查：

此函式負責：

- 清除舊 Mesh Sections。
- 銷毀額外建立的 Mesh Chunk。
- 保留固定的 `WaterMesh` Component。
- 清空 `WaterMeshChunks` 陣列。

若沒有正確清除，可能出現不同影格的水面重疊。

---

## 14. 目前開發狀態

### 14.1 已完成項目

- [x] Unreal Engine 5.8.3 專案建立。
- [x] Visual Studio 2022 C++ 開發環境。
- [x] DEM CSV 讀取與地形 Mesh 生成。
- [x] PINN frame CSV 讀取。
- [x] Raster 尺寸與統計資料取得。
- [x] DEM 雙線性內插。
- [x] Raster 像素座標轉換。
- [x] 地形高程與水深整合。
- [x] Procedural Mesh 水面生成。
- [x] Water Mesh Chunk 分塊生成。
- [x] 舊水面 Mesh 清除。
- [x] PINN GUI 新 prediction 資料夾自動監測。
- [x] CSV 穩定性與 frame 完整性驗證。
- [x] UE 手動 `/predict` HTTP API 呼叫。
- [x] 動態 frame 數量讀取。
- [x] Timer 動畫切換。
- [x] 動畫播放完成後停止。

### 14.2 後續改善項目

- [ ] Water Material 外觀優化。
- [ ] 水面視覺高度倍率控制。
- [ ] 動畫暫停與繼續。
- [ ] 動畫重新播放。
- [ ] 動畫播放速度控制。
- [ ] 顯示目前模擬時間。
- [ ] 顯示即時最大水深與平均水深。
- [ ] 大型 Mesh 更新效能優化。
- [ ] 與其他 GIS 圖層整合。
- [ ] 最終場景與展示畫面整合。

---

## 15. 專案後續開發方向

後續建議依照以下順序進行：

1. 完成 Unreal Engine 地形與淹水範圍的空間對齊。
2. 優化 Water Material。
3. 增加水深視覺倍率控制。
4. 增加動畫暫停、繼續與重新播放功能。
5. 增加模擬時間與水深資訊顯示。
6. 優化大量 Procedural Mesh 的生成與更新效率。
7. 整合道路、建築物、人口與避難所等 GIS 圖層。
8. 擴充 What-If 模擬資料與 API 操作介面。
9. 完成智慧城市數位孿生淹水模擬平台的展示與測試。

---

## 16. 重要檔案與路徑整理

| 用途 | 路徑 |
|---|---|
| Unreal 專案 | `C:\Users\jeff2\Documents\Unreal Projects\MyProject\` |
| 專案檔案 | `MyProject.uproject` |
| C++ Header | `Source\MyProject\GeoTIFFReaderActor.h` |
| C++ CPP | `Source\MyProject\GeoTIFFReaderActor.cpp` |
| DEM CSV | `C:\Users\jeff2\processing\Minxiong_DEM_Clipped.csv` |
| PINN GUI 輸出根目錄 | `C:\Users\jeff2\Desktop\PINN\outputs\minxiong\user_predictions\` |
| GUI prediction 資料夾 | `prediction_*` |
| 水深影格 | `frame_000.csv` 起，數量依模擬結果而定 |
| PINN API | `http://127.0.0.1:8765` |

---

## 17. 開發注意事項

1. 修改 C++ Header 後，應確認 Unreal Header Tool 能正常產生程式碼。
2. 修改 C++ CPP 後，應重新編譯並確認 Build 成功。
3. 不要在尚未確認 DEM 載入成功前生成水面。
4. 不要在切換影格時重複載入 DEM。
5. 不要將 PINN 的模擬時間與 UE 動畫播放時間混為一談。
6. 不要將水深單位（公尺）與 UE 世界座標單位（公分）混淆。
7. 不要直接使用不同 Raster 的相同像素索引來取得 DEM 高程。
8. 成功載入新影格後才清除舊 Mesh；CSV 載入失敗時保留目前水面。
9. PINN 原始輸出資料應保留，不應直接為了視覺效果修改原始預測值。
10. 若要在其他電腦執行，必須重新確認 DEM、PINN 輸出目錄及 API 位址。
11. 完成新功能後，應同步更新 README，確保文件與實際程式碼一致。

---

**文件用途：** 記錄 Unreal Engine 專案環境、DEM/CSV 淹水資料、PINN API、自動結果同步、C++ 水面生成及動畫流程。

**目前版本：** UE 5.8.3 / PINN API / GUI CSV Auto Sync / Procedural Water Mesh