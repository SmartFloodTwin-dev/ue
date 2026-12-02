# PINN 模擬結果與 Unreal Engine 自動同步系統

## 1. 專案功能概述

本模組負責將 PINN 淹水模擬結果自動同步至 Unreal Engine，讓使用者可以直接透過 PINN GUI 修改模擬參數、執行模擬，並在 Unreal Engine 中自動載入最新的淹水結果。

本次實作採用**資料夾輪詢（Polling）**方式，不需要修改原本 PINN 專案，也不需要重新啟動 Unreal Engine，即可持續偵測新的模擬結果。

### 核心功能

- 自動監測 PINN GUI 產生的新預測資料夾。
- 定期檢查 CSV 檔案是否完成寫入。
- 透過檔案簽章確認輸出資料是否穩定。
- 在背景執行緒驗證 CSV 完整性。
- 驗證成功後，自動載入最新預測結果。
- 自動更新水面 Mesh 並播放淹水動畫。
- 新資料載入失敗時，盡可能保留目前顯示的水面。
- 保留原本 FastAPI `/predict` 手動預測功能。

---

## 2. 系統架構

### 2.1 整體資料流程

```text
┌──────────────────────────┐
│       PINN GUI            │
│                          │
│  修改降雨量、模擬時間等參數 │
└────────────┬─────────────┘
             │
             ▼
┌──────────────────────────┐
│       PINN Model          │
│                          │
│  執行淹水預測              │
└────────────┬─────────────┘
             │
             ▼
┌──────────────────────────┐
│   user_predictions       │
│                          │
│   prediction_*/          │
│       frame_000.csv      │
│       frame_001.csv      │
│       frame_002.csv      │
│       ...                │
└────────────┬─────────────┘
             │
             │ 每 2 秒檢查
             ▼
┌──────────────────────────┐
│  Unreal Engine Actor     │
│                          │
│  1. 搜尋最新預測資料夾     │
│  2. 檢查檔案簽章           │
│  3. 等待連續 3 次穩定      │
│  4. 背景驗證 CSV           │
└────────────┬─────────────┘
             │
             │ 驗證成功
             ▼
┌──────────────────────────┐
│  LoadPredictionFiles()   │
│                          │
│  更新預測資料路徑與影格數量 │
└────────────┬─────────────┘
             │
             ▼
┌──────────────────────────┐
│  StartFloodAnimation()   │
│                          │
│  載入 CSV                 │
│  更新 Water Mesh         │
│  播放淹水動畫              │
└──────────────────────────┘
```

### 2.2 系統分工

| 元件 | 負責工作 |
|---|---|
| PINN GUI | 使用者介面、模擬參數設定、啟動預測 |
| PINN Model | 計算淹水深度與速度 |
| FastAPI | 提供原有 HTTP 預測服務 |
| CSV 輸出 | 儲存各時間點的淹水模擬結果 |
| GeoTIFFReaderActor | 偵測資料夾、驗證 CSV、載入資料 |
| Water Mesh | 根據淹水深度產生水面 |
| Animation Timer | 控制各時間影格的播放 |

---

## 3. 重要檔案與資料夾位置

### 3.1 Unreal Engine 專案

專案位置：

```text
C:\Users\jeff2\Documents\Unreal Projects\MyProject
```

本次修改的檔案：

```text
MyProject/
└── Source/
    └── MyProject/
        ├── GeoTIFFReaderActor.h
        └── GeoTIFFReaderActor.cpp
```

### 3.2 PINN 專案

PINN 專案根目錄：

```text
C:\Users\jeff2\Desktop\PINN
```

GUI 預測結果監測目錄：

```text
C:\Users\jeff2\Desktop\PINN\outputs\minxiong\user_predictions
```

預期資料夾結構：

```text
user_predictions/
│
├── prediction_YYYYMMDD_HHMMSS_xxxxx/
│   ├── frame_000.csv
│   ├── frame_001.csv
│   ├── frame_002.csv
│   └── ...
│
├── prediction_YYYYMMDD_HHMMSS_yyyyy/
│   ├── frame_000.csv
│   ├── frame_001.csv
│   └── ...
│
└── ...
```

注意：實際資料夾名稱以 PINN GUI 產生的結果為準。

### 3.3 DEM 資料

目前 Unreal Engine 使用的裁剪後民雄 DEM：

```text
C:\Users\jeff2\Desktop\PINN\data\minxiong\裁剪后民雄.tif
```

UE 使用的地形 CSV：

```text
C:\Users\jeff2\processing\Minxiong_DEM_Clipped.csv
```

本次自動同步功能不修改 DEM 來源與地形載入流程。

---

## 4. Unreal Engine 自動同步實作

主要實作集中在：

```text
GeoTIFFReaderActor.h
GeoTIFFReaderActor.cpp
```

### 4.1 BeginPlay()

Actor 啟動時執行：

1. 呼叫原本的 `LoadTerrainCSV()` 載入地形資料。
2. 呼叫 `GenerateFullTerrainMesh()` 建立地形。
3. 地形載入成功後，啟動預測資料夾監測 Timer。
4. 不再自動呼叫 `StartPrediction()`。
5. 不再自動載入舊的固定預測資料夾。

這樣可以避免 Unreal Engine 啟動時自行觸發 PINN 預測，讓 PINN GUI 成為主要的模擬啟動入口。

### 4.2 PollLatestPrediction()

負責定期監測預測資料夾。

主要工作：

- 搜尋 `user_predictions` 底下的 `prediction_*` 資料夾。
- 找出最新的候選預測結果。
- 建立檔案簽章。
- 確認資料夾內的 CSV 是否持續穩定。
- 達到穩定條件後，啟動完整 CSV 驗證。

預設輪詢間隔：

```cpp
PredictionPollIntervalSeconds = 2.0f;
```

也就是每 2 秒檢查一次。

### 4.3 FindLatestPredictionDirectory()

負責尋找最新的預測資料夾。

判斷方式：

1. 優先解析資料夾名稱中的時間戳記。
2. 使用檔案系統修改時間作為次要排序依據。
3. 排除沒有 `frame_*.csv` 的資料夾。
4. 找出最新且包含有效影格檔案的候選資料夾。

這樣可以避免只使用字串排序或單純依照修改時間判斷，造成載入錯誤的預測結果。

### 4.4 BuildPredictionFrameSignature()

負責建立預測資料的檔案簽章。

簽章包含：

- CSV 檔案數量。
- CSV 檔案名稱。
- CSV 檔案大小。
- CSV 檔案修改時間。

預設需要連續 3 次輪詢取得相同簽章，才會認定檔案已經穩定。

以 2 秒輪詢間隔估算，通常需要約 6 秒的穩定觀察時間。

注意：這是檔案穩定性檢查，不代表能絕對保證 PINN 程式已經結束。若輸出過程中長時間暫停，仍可能需要額外的完成標記機制才能完全確認模擬結束。

### 4.5 ValidatePredictionFrames()

負責完整驗證新預測結果。

驗證工作包括：

- 確認影格檔案從 `frame_000.csv` 開始。
- 確認影格編號連續。
- 確認 CSV 檔案存在且非空。
- 確認 CSV 欄位格式正確。
- 確認資料內容可以正常讀取。
- 檢查數值、網格索引、座標與重複格點。
- 驗證所有影格，而不只是第一個影格。

本次實作將目錄掃描與完整 CSV 驗證放在 ThreadPool 背景執行緒，避免大型 CSV 驗證阻塞 Unreal Engine 的 Game Thread。

背景執行緒不直接操作 UObject 或 Mesh。

### 4.6 LoadPredictionFiles()

驗證成功後，使用原本的 `LoadPredictionFiles()` 載入影格檔案清單。

負責：

- 設定新的 `PredictionDirectory`。
- 更新 `TotalFrameCount`。
- 確認影格順序。
- 更新預測資料狀態。

不固定假設只有 4 個或 21 個影格，依照實際 CSV 數量決定。

### 4.7 StartFloodAnimation()

完成資料載入後，呼叫原本的動畫流程。

主要工作：

1. 清除舊的動畫 Timer。
2. 將目前影格索引設為 0。
3. 載入第一個 CSV。
4. 產生第一個水面 Mesh。
5. 影格數大於 1 時，啟動動畫 Timer。
6. 透過 `AdvanceToNextFrame()` 持續切換影格。

### 4.8 LoadAndGenerateFrame()

本次特別調整的函式。

原本流程可能在 CSV 載入前就清除目前水面，導致新 CSV 讀取失敗時，原本的水面也一起消失。

修改後的流程：

```text
讀取新影格 CSV
       │
       ▼
CSV 載入成功？
   │         │
  否         是
   │         │
   ▼         ▼
保留舊水面   清除舊水面
             │
             ▼
         產生新水面 Mesh
```

這樣可以降低新資料載入失敗時造成畫面中斷的風險。

---

## 5. Timer 與非同步處理

本模組有兩種不同用途的 Timer。

| Timer | 功能 |
|---|---|
| PredictionPollingTimerHandle | 定期監測新的預測資料夾 |
| AnimationTimerHandle | 控制淹水影格播放 |

兩者必須獨立，不能因為動畫結束就停止資料夾監測。

### 執行緒分工

| 工作 | 執行位置 |
|---|---|
| 搜尋預測資料夾 | ThreadPool |
| 建立檔案簽章 | ThreadPool |
| 驗證 CSV 完整性 | ThreadPool |
| 更新 Actor 狀態 | Game Thread |
| 更新 Timer | Game Thread |
| 建立與更新 Mesh | Game Thread |
| 播放淹水動畫 | Game Thread |

### EndPlay()

Actor 結束時需要清除：

- `PredictionPollingTimerHandle`
- `AnimationTimerHandle`

同時透過結束狀態避免非同步工作完成後繼續處理已經結束的 Actor。

---

## 6. 使用方式

### 6.1 啟動前準備

1. 啟動 PINN 所需的 FastAPI 服務。
2. 確認 PINN GUI 可以正常開啟。
3. 確認 GUI 的輸出目錄為：

```text
C:\Users\jeff2\Desktop\PINN\outputs\minxiong\user_predictions
```

4. 開啟 Unreal Engine 專案。
5. 確認場景中存在 `GeoTIFFReaderActor`。
6. 確認同步功能已啟用。
7. 開啟 Output Log。

### 6.2 執行第一次模擬

1. 在 Unreal Engine 按下 Play。
2. 等待地形載入。
3. 確認 Output Log 出現監測啟動訊息。
4. 切換至 PINN GUI。
5. 設定降雨量、降雨時間與模擬時間。
6. 執行 PINN 預測。
7. 等待 GUI 完成輸出。
8. Unreal Engine 自動偵測新資料夾。
9. 驗證成功後自動載入並播放水面動畫。

### 6.3 執行第二次模擬

不需要重新啟動 Unreal Engine。

1. 保持 Unreal Engine 在 PIE 執行狀態。
2. 回到 PINN GUI。
3. 修改模擬參數。
4. 再次執行預測。
5. 等待新的 `prediction_*` 資料夾產生。
6. Unreal Engine 自動偵測第二次結果。
7. 通過驗證後切換至新的水面資料。

每次 GUI 產生新的預測資料夾，都可以透過相同流程更新 Unreal Engine 的淹水結果。

### 6.4 Linux（x86_64）

使用 Unreal Engine 5.8 與對應的 Linux 工具鏈。專案使用 Vulkan SM6，並直接讀取地形和淹水 CSV。請在專案根目錄執行以下命令，並將 `UE_ROOT` 指向 Unreal Engine 的安裝目錄。[Epic Games Linux 開發指南](https://dev.epicgames.com/documentation/en-us/unreal-engine/linux-development-quickstart-for-unreal-engine?application_version=5.8)

```bash
UE_ROOT=/path/to/UnrealEngine
"$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh" MyProjectEditor Linux Development \
  -Project="$PWD/MyProject.uproject"
"$UE_ROOT/Engine/Binaries/Linux/UnrealEditor" "$PWD/MyProject.uproject" /Game/NewMap
```

啟動編輯器並按下 Play 前，請依下表放置 DEM CSV 並設定 PINN 的輸出位置。路徑和檔名需符合 Linux 的大小寫。也可以在場景中選取 `GeoTIFFReaderActor`，將這些屬性改成實際的 Linux 絕對路徑。

| Actor 屬性 | Linux 編輯器中的預設路徑（相對於專案根目錄） |
|---|---|
| `TerrainCSVPath` | `Saved/PINN/Minxiong_DEM_Clipped.csv` |
| `UserPredictionsRoot` | `Saved/PINN/outputs/minxiong/user_predictions` |
| `PredictionDirectory` | `Saved/PINN/outputs/minxiong/prediction` |

Linux 發行版可用 `BuildCookRun` 建置與打包。下例會包含 `NewMap` 和專案預設地圖，並將結果輸出至 `Saved/Packaged`。

```bash
"$UE_ROOT/Engine/Build/BatchFiles/RunUAT.sh" BuildCookRun \
  -project="$PWD/MyProject.uproject" -platform=Linux -clientconfig=Development \
  -map=/Game/NewMap+/Engine/Maps/Templates/OpenWorld \
  -build -cook -stage -pak -package -archive -archivedirectory="$PWD/Saved/Packaged" -noP4
```

執行打包後的 `./MyProject.sh /Game/NewMap` 可直接開啟淹水地圖。加上 `-userdir=/path/to/runtime` 可將資料位置指定為 `/path/to/runtime/Saved/PINN`。啟動日誌會顯示 DEM CSV 的完整路徑。

---

## 7. Output Log 訊息

正常執行時，應該能看到以下類型的訊息：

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

### 常見狀況

| 訊息或現象 | 可能原因 | 處理方式 |
|---|---|---|
| 找不到預測資料夾 | GUI 尚未輸出資料 | 確認 GUI 是否成功執行 |
| CSV 尚未穩定 | 檔案仍在寫入 | 等待下一輪檢查 |
| CSV validation failed | CSV 格式或資料有問題 | 檢查影格檔案與欄位 |
| 沒有播放動畫 | 只有一個影格或載入失敗 | 確認影格數量及載入日誌 |
| 沒有偵測第二次結果 | 新資料夾未被辨識 | 檢查資料夾名稱及輸出位置 |
| 新結果載入失敗 | CSV 讀取或 Mesh 生成失敗 | 檢查錯誤訊息，確認舊水面是否保留 |

---

## 8. 原有 HTTP API 功能保留

本次修改沒有移除原本的 HTTP 預測功能。

保留的函式：

```cpp
StartPrediction();
OnPredictionResponse();
```

原本的 API 位址：

```text
http://127.0.0.1:8765/predict
```

### 兩種預測流程

| 流程 | 啟動方式 |
|---|---|
| GUI 自動同步 | 使用者在 PINN GUI 執行模擬 |
| 原有 HTTP 預測 | 透過 Unreal Engine 原本的 `StartPrediction()` 手動觸發 |

目前 `BeginPlay()` 不會自動呼叫 `StartPrediction()`，因此 GUI 自動同步不會重複啟動一次 PINN 預測。

---

## 9. 修改範圍與保護項目

### 本次修改的檔案

```text
Source/MyProject/GeoTIFFReaderActor.h
Source/MyProject/GeoTIFFReaderActor.cpp
```

### 未修改的項目

- PINN Python 程式。
- PINN GUI。
- FastAPI 服務。
- PINN 模型與權重。
- DEM 原始資料。
- DEM CSV。
- 地形座標轉換。
- 地形雙線性取樣。
- 地形 Mesh 生成。
- 水面座標系統。
- 水面材質與分塊 Mesh 生成邏輯。

### 地形座標設定

以下既有設定不應因為自動同步功能而任意更動：

```cpp
CoordinateOriginX = 193380.0;
CoordinateOriginY = 2603740.0;

TerrainOriginX = 186100.0;
TerrainOriginY = 2609180.0;

TerrainPixelSizeX = 20.0;
TerrainPixelSizeY = -20.0;

TerrainVerticalScale = 100.0f;
```

這些參數與目前 DEM、地形及水面位置對齊有關。

---

## 10. 編譯與測試紀錄

### 編譯環境

| 項目 | 版本或設定 |
|---|---|
| 作業系統 | Windows 11 |
| Unreal Engine | 5.8.3 |
| Target | MyProjectEditor |
| Platform | Win64 |
| Configuration | Development |

編譯命令：

```powershell
& 'C:\Program Files\Epic Games\UE_5.8\Engine\Build\BatchFiles\Build.bat' MyProjectEditor Win64 Development '-Project=C:\Users\jeff2\Documents\Unreal Projects\MyProject\MyProject.uproject' -WaitMutex -FromMsBuild
```

### 已完成測試

- [x] Unreal Engine 5.8.3 C++ 編譯成功。
- [x] 只修改指定的 `.h` 與 `.cpp`。
- [x] PINN 專案未修改。
- [x] GUI 產生新預測資料夾後，UE 能自動偵測。
- [x] 新 CSV 通過驗證後，UE 能自動載入。
- [x] 水面能正常更新及播放動畫。
- [x] 不重新啟動 UE，第二次 GUI 模擬結果也能自動同步。
- [x] 不會因為新模擬而自動重複呼叫 `/predict`。

---

## 11. 後續維護注意事項

### 11.1 不要任意更改 CSV 格式

目前系統依照既有 `LoadWaterCSV()` 的資料格式讀取 CSV。

目前確認的欄位為：

```csv
time_s,row,col,x_m,y_m,depth_m,u_m_s,v_m_s,speed_m_s
```

共 9 欄：

| 欄位 | 意義 |
|---|---|
| time_s | 模擬時間（秒） |
| row | 網格列索引 |
| col | 網格行索引 |
| x_m | X 座標（公尺） |
| y_m | Y 座標（公尺） |
| depth_m | 淹水深度（公尺） |
| u_m_s | X 方向流速（m/s） |
| v_m_s | Y 方向流速（m/s） |
| speed_m_s | 流速大小（m/s） |

若未來修改 PINN CSV 輸出欄位，必須同步檢查：

- `ValidatePredictionFrames()`
- `LoadWaterCSV()`

避免驗證通過後，實際載入卻失敗。

### 11.2 不要混用兩種 Timer

`PredictionPollingTimerHandle` 負責找新資料。

`AnimationTimerHandle` 負責播放動畫。

修改動畫邏輯時，不要不小心清除資料夾監測 Timer。

### 11.3 不要讓背景執行緒操作 Mesh

ThreadPool 只負責檔案掃描及 CSV 驗證。

所有 Actor 狀態、Timer 與 Mesh 更新，都必須在 Game Thread 執行。

### 11.4 修改 LoadAndGenerateFrame() 前要注意

這個函式負責載入單一影格並更新水面。

修改時必須確認：

1. 新 CSV 能成功讀取。
2. 讀取失敗時不會先清除舊水面。
3. Mesh 更新仍使用原本座標轉換。
4. 不影響既有水面分塊生成方式。

### 11.5 修改後必須重新編譯及測試

至少執行以下檢查：

- C++ 編譯。
- PIE 地形載入。
- 第一次 GUI 模擬。
- 第二次 GUI 模擬。
- 新結果載入失敗時的保護行為。

---

## 12. 最終成果

目前已完成 PINN GUI 與 Unreal Engine 的自動同步功能。

使用者只需要在 PINN GUI 修改參數並執行模擬，Unreal Engine 就會定期監測輸出資料夾，在確認 CSV 穩定且驗證成功後，自動載入最新預測結果並更新淹水動畫。

本次採用獨立輪詢 Timer 與背景 CSV 驗證，不需要修改 PINN 原始程式，也保留既有 HTTP API 預測功能。

**目前系統已通過編譯，並完成第一次及第二次 GUI 模擬結果的自動同步測試。**