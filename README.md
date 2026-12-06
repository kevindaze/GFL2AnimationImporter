# 少女前線 2：角色姿勢啟動器

實驗版 0.6（原生渲染回呼）。目標是在整備／角色預覽或休息室選擇一位角色，控制左手、右手或雙手舉起，並可恢復原動作。

**0.6 已通過編譯及離線測試，遊戲內掃描與舉手待驗證。** 本版透過 Unity Application.InvokeOnBeforeRender 原生入口在主執行緒掃描，並停用自訂 managed assembly 的啟動呼叫。以下為歷史診斷紀錄。 0.5 日誌確認 assembly 已載入，但第 7 階段呼叫元件啟動方法發生原生錯誤，沒有進入 managed 日誌或掃描。0.6 改為無參數入口，透過反射執行，並加入完整錯誤位址及 minidump；此版優先驗證元件能否啟動。0.4 的控制器 hook 曾啟用，但沒有收到預期回呼。

## 使用

1. 完整關閉舊遊戲與舊啟動器。以系統管理員身分開啟 `artifacts-v0.6\GFL2.Launcher.exe`，保留同資料夾的所有 DLL。
2. 按「① 開啟官方啟動器」，正常啟動遊戲、登入並進入主畫面。
3. 按「② 主畫面就緒後連接」。啟動按鈕不注入模組，也不直接啟動遊戲執行檔。
4. 開啟「人形」並選擇一位角色，停在整備的 3D 模型畫面，也可以使用休息室。
5. 按「重新掃描角色」，選擇清單內的角色，依下方完整階層確認目標。清單會包含目前各 scene 的啟用中、帶有 SkinnedMeshRenderer 子物件的 Animator，不再假設角色與整備控制器位於同一 scene。
6. 選擇手臂與強度，按「舉手」；按「恢復原本動作」取消。

關閉啟動器會送出取消指令，需等遊戲下一次更新才會處理。強制終止啟動器不會執行關閉事件，可重新開啟並連接，或重啟遊戲。模組 DLL 與 managed assembly 都不支援行程內熱替換；每次更新須完整重啟遊戲。

## 新的更新與掃描機制

原生 DLL 只在使用者連接後執行 `GF2_Start`：核對 IL2CPP 核心，連接執行緒，透過 `Assembly.Load(byte[])` 載入 `GFL2.Pose.Managed.dll`，取得 `Entry.Start()` 的反射物件，再執行 `MethodBase.Invoke(null, null)`。路徑與行程 ID 透過遊戲行程內的 `GFL2_POSE_HOME`、`GFL2_POSE_PID` 環境值傳遞，不修改使用者或系統環境設定。

Managed 入口先註冊 `Application.onBeforeRender`，等待 Unity 主執行緒回呼，再建立持續存在的 `Driver : MonoBehaviour`。每幀掃描指令與姿勢更新由該元件的 `LateUpdate` 處理。此路徑不安裝 0.4 的角色控制器 hook，也沒有新增 managed P/Invoke 宣告。

設計依據：[HybridCLR 載入與執行](https://www.hybridclr.cn/en/docs/basic/runhotupdatecodes)、[Unity 2019.4 Application.onBeforeRender](https://docs.unity3d.com/2019.4/Documentation/ScriptReference/Application-onBeforeRender.html)。這些文件證明一般機制；此客戶端的實際支援情況仍需日誌確認。

掃描只處理模型清單，使用者按「舉手」後才修改所選 Animator。骨架使用標準 Humanoid 上臂／前臂／手掌，或常見 Generic 骨名。只覆寫手臂旋轉，不關閉 Animator。上一幀仍由本模組擁有的輸出會先還原基線，避免累積；取消時保留遊戲已更新的旋轉。角色物件失效、停用或更換 scene 時釋放綁定。

## 診斷

| 檔案 | 用途 |
| --- | --- |
| `launcher.log` | 行程權限、DLL 載入、明確初始化與啟動器錯誤 |
| `runtime.log` | IL2CPP 初始化、managed assembly 載入、主執行緒回呼、掃描數量與綁定錯誤 |
| `native-fault.txt` | 原生錯誤碼、模組位移、指令／暫存器及失敗存取位址 |
| `native-fault.dmp` | 發生原生錯誤時留在本機的 minidump，包含例外執行緒堆疊以供除錯 |
| `status.ini` | 狀態、行程 ID、目標角色 ID 與候選數量 |
| `actors.tsv` | 可選 Animator 的 ID、名稱、Transform 階層 |
| `scan.txt` | 掃描時的 Animator 階層、skinned 子物件數、Animator enabled 狀態與 scene handle |
| `bones.txt` | 最近嘗試綁定角色的骨頭完整階層 |
| `command.ini` | 啟動器送出的開關、角色、手臂、強度與掃描序號 |

`Managed assembly loaded` 只代表程式已載入。出現 `Unity driver created on main thread` 及 `First managed LateUpdate received` 才代表更新元件開始工作。掃描後應出現掃描總數與骨架模型數；若為零，保留 `scan.txt`。若找到模型但骨名不符，保留 `bones.txt`。

若顯示「存取被拒」，關閉模組啟動器，在檔案總管右鍵 `.exe` →「以系統管理員身分執行」，自行完成 Windows 提示後再連接。新版記錄管理員狀態與被拒步驟，不會自動提權或調整系統設定。路徑檢查使用 [QueryFullProcessImageNameW](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-queryfullprocessimagenamew) 的有限查詢權限；載入模組仍需要對應的行程權限。

## 適配與建置

- 本機客戶端設定版本：`3.0.5400`。
- UnityPlayer：`2019.4.40.16762411`。
- GameAssembly SHA-256：`CB823D7E372BA2741B2732C3E865C076EEF43B0BEC63474BC150862E8D00C7E9`。
- 遊戲更新後須重新分析；目前拒絕其他 GameAssembly 雜湊。
- 建置需要 Windows x64、.NET 6 SDK、Visual Studio C++ x64 工具，以及本機遊戲的 reference assemblies。

```powershell
cd G:\Project\GFL2-mod\GFL2-Launcher
.\build.ps1 -Test -OutputDirectory artifacts-v0.6
```

`build-managed.ps1` 僅把本機 `Codes/*.dll.bytes` 複製到被忽略的 `build/managedrefs`，作為 C# 編譯參考。不修改或重新發佈遊戲程式庫，也不依賴 NuGet 套件。

啟動器自我檢查驗證 managed 元件的入口、LateUpdate 簽名、參考程序集及沒有新 P/Invoke，並驗證有限權限路徑查詢、客戶端雜湊、指令格式、原生初始化匯出 RVA，以及單純載入 DLL 不會啟動 Unity 呼叫。舊原生旋轉與共用 hook 測試保留作回歸，但 0.5 的主要掃描／姿勢實作改在 managed 元件；這些原生測試不代表 managed 實機效果。

Better-Endfield 僅作機制參考，未修改該專案或複製其 AGPL 模組程式碼。保留的第三方程式碼為 MinHook，授權見 `native/third_party/minhook/LICENSE.txt`；發行目錄包含 `LICENSE.MinHook.txt`。

