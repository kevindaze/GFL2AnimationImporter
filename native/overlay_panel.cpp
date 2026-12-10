#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "overlay_panel.h"
#include "character_roster.h"
#include "free_camera.h"
#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <atomic>
#include <filesystem>
#include <map>
#include <sstream>
#include <vector>

namespace GflPanel {
namespace {

HANDLE threadHandle = nullptr;
DWORD threadId = 0;
std::atomic<HWND> panelWnd{nullptr};
std::atomic_bool visible{true}, closing{false}, mouseCaptured{false}, editing{false};
ReadFn readSnapshot = nullptr;
ExecFn executeCmd = nullptr;

HWND ownerWnd = nullptr;
HWND markerWnd = nullptr;
HINSTANCE moduleInst = nullptr;
HFONT fontRegular = nullptr, fontTitle = nullptr, fontNote = nullptr;

bool expanded = false;
int currentPage = 1; // 0=Import, 1=Anim&Pairs, 2=Bones, 3=ExternalModels, 4=Spawn, 5=Freecam
int selectedSlot = 0;
int scrollPos = 0;
int panelWidth = 460, panelHeight = 44;
int offsetX = 18, offsetY = 64;
int hoverRow = -1, hoverX = -1, hoverY = -1;
int pressedRow = -1;
int dragSliderRow = -1;
bool draggingHeader = false, headerMoved = false;
POINT dragOrigin{};
bool ownerWasEnabled = false, prevNum0 = false, modalOpen = false;
RECT savedClip{};
int cursorIncrements = 0;
int uiLang = 0; // 0=zh-TW, 1=English, 2=Japanese
bool uiLangSynced = false;
std::wstring transientError;

Snapshot snap;
std::map<std::string, bool> groups{
    {"secImport", true}, {"secMasterLibrary", true}, {"secLibrary", true},
    {"secCalibration", true}, {"grpPairList", true}, {"grpPartnerCal", true}, {"grpMasterCal", true},
    {"secAttach", true}, {"secSound", true}, {"secPresets", true}, {"grpSlotList", false},
    {"secBones", true}, {"secFreecam", true},
    {"secExprAuto", true}, {"secExprSimple", true}, {"grpExprEyes", true}, {"grpExprMouth", true}, {"grpExprBlush", true},
    {"secExprStudio", true}, {"grpStudioLimits", false}, {"grpStudioEyes", true}, {"grpStudioBrows", true}, {"grpStudioMouth", true}, {"grpStudioBlush", true},
    {"secExtModels", true}, {"secMaster", true}, {"secSpawn", true}, {"secModularParts", true}, {"secWhitelist", false},
    {"grpTrim", false}, {"grpMasterTrim", false}
};

struct SliderState {
    bool active = false;
    Command cmd{};
    float initial = 0.f, low = 0.f, high = 1.f, step = 0.1f;
    int startX = 0;
    float pixels = 1.f;
    float ValueAt(int x) const {
        float raw = initial + (x - startX) * (high - low) / std::max(1.f, pixels);
        return std::clamp(std::round(raw / step) * step, low, high);
    }
} sliderDrag;

struct Row {
    std::wstring label;
    Action action = Action::StopMotion;
    int index = 0;
    float value = 0.f;
    std::string key;
    std::string group;
    bool title = false;
    bool notice = false;
    bool paired = false;
    bool slider = false;
    bool disabled = false;
    bool leftDisabled = false;
    bool rightDisabled = false;
    bool isPairListRow = false;
    bool isClipRow = false;
    bool isActorBar = false;
    bool isPageBar = false;
    Action rightAction = Action::StopMotion;
    int rightIndex = 0;
    std::wstring rightLabel;
    float low = 0.f, high = 1.f, step = 0.1f;
    int depth = 0;
    int y = 0;
    int rowHeight = 34;
};

std::vector<Row> rows;

const wchar_t* L(const wchar_t* zh, const wchar_t* en, const wchar_t* ja = nullptr) {
    if (uiLang == 1) return en;
    if (uiLang == 2) return ja ? ja : en;
    return zh;
}

std::wstring Wide(const std::string& text) {
    if (text.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0);
    std::wstring out(n, L' ');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), int(text.size()), out.data(), n);
    return out;
}

std::string Utf8(const std::wstring& text) {
    if (text.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), int(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring Seconds(float s) {
    wchar_t buf[32]{};
    swprintf_s(buf, L"%.2f", s);
    return buf;
}

std::wstring HotkeyLabel(int vk) {
    if (vk >= VK_F1 && vk <= VK_F12) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    return std::wstring(1, wchar_t(vk));
}

void Fill(HDC dc, RECT r, COLORREF color) {
    HBRUSH b = CreateSolidBrush(color);
    FillRect(dc, &r, b);
    DeleteObject(b);
}

void DrawLabel(HDC dc, const std::wstring& text, RECT r, COLORREF color = RGB(234, 240, 246), UINT align = DT_LEFT) {
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), int(text.size()), &r, align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void SetExpanded(HWND wnd, bool open) {
    if (open == expanded && editing.load() == open) return;
    if (open) {
        if (!ownerWnd || !IsWindow(ownerWnd)) return;
        GetClipCursor(&savedClip);
        ownerWasEnabled = IsWindowEnabled(ownerWnd) != FALSE;
        SetWindowLongPtrW(wnd, GWL_EXSTYLE, GetWindowLongPtrW(wnd, GWL_EXSTYLE) & ~LONG_PTR(WS_EX_NOACTIVATE));
        if (ownerWasEnabled) EnableWindow(ownerWnd, FALSE);
        ShowWindow(wnd, SW_SHOW);
        if (!SetForegroundWindow(wnd)) {
            if (ownerWasEnabled) EnableWindow(ownerWnd, TRUE);
            SetWindowLongPtrW(wnd, GWL_EXSTYLE, GetWindowLongPtrW(wnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
            expanded = false;
            editing = false;
            transientError = L(L"無法取得面板焦點，請再按一次 Num0",
                               L"Could not focus panel; press Num0 again",
                               L"パネルのフォーカス取得に失敗。Num0 をもう一度押してください");
            return;
        }
        SetFocus(wnd);
        ClipCursor(nullptr);
        cursorIncrements = 0;
        while (cursorIncrements < 16) {
            ++cursorIncrements;
            if (ShowCursor(TRUE) >= 0) break;
        }
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
        editing = true;
        expanded = true;
        transientError.clear();
    } else {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        bool ourFg = (pid == GetCurrentProcessId());
        editing = false;
        expanded = false;
        ReleaseCapture();
        mouseCaptured = false;
        dragSliderRow = -1;
        draggingHeader = false;
        while (cursorIncrements > 0) {
            ShowCursor(FALSE);
            --cursorIncrements;
        }
        if (ownerWasEnabled && IsWindow(ownerWnd)) EnableWindow(ownerWnd, TRUE);
        ownerWasEnabled = false;
        SetWindowLongPtrW(wnd, GWL_EXSTYLE, GetWindowLongPtrW(wnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
        if (ourFg && IsWindow(ownerWnd)) {
            SetForegroundWindow(ownerWnd);
            ClipCursor(&savedClip);
        }
    }
    scrollPos = 0;
    if (executeCmd) executeCmd({Action::UiMode, 0, open ? 1.f : 0.f});
}

// Modal text input dialog (for renaming pair or saving slice)
struct TextDialogData { std::wstring title, prompt, value; };
INT_PTR CALLBACK TextDialogProc(HWND dlg, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_INITDIALOG) {
        auto* d = reinterpret_cast<TextDialogData*>(l);
        SetWindowLongPtrW(dlg, DWLP_USER, l);
        SetWindowTextW(dlg, d->title.c_str());
        CreateWindowW(L"STATIC", d->prompt.c_str(), WS_CHILD | WS_VISIBLE, 12, 12, 260, 20, dlg, nullptr, moduleInst, nullptr);
        auto edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", d->value.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL, 12, 36, 260, 26, dlg, (HMENU)100, moduleInst, nullptr);
        SendMessageW(edit, EM_SETLIMITTEXT, 80, 0);
        CreateWindowW(L"BUTTON", L(L"確定", L"OK", L"OK"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 100, 76, 80, 28, dlg, (HMENU)IDOK, moduleInst, nullptr);
        CreateWindowW(L"BUTTON", L(L"取消", L"Cancel", L"キャンセル"), WS_CHILD | WS_VISIBLE | WS_TABSTOP, 192, 76, 80, 28, dlg, (HMENU)IDCANCEL, moduleInst, nullptr);
        SetFocus(edit);
        SendMessageW(edit, EM_SETSEL, 0, -1);
        return FALSE;
    }
    if (msg == WM_COMMAND) {
        if (LOWORD(w) == IDOK) {
            auto* d = reinterpret_cast<TextDialogData*>(GetWindowLongPtrW(dlg, DWLP_USER));
            wchar_t buf[82]{};
            GetDlgItemTextW(dlg, 100, buf, 81);
            if (!buf[0]) return TRUE;
            d->value = buf;
            EndDialog(dlg, IDOK);
            return TRUE;
        }
        if (LOWORD(w) == IDCANCEL) { EndDialog(dlg, IDCANCEL); return TRUE; }
    }
    if (msg == WM_CLOSE) { EndDialog(dlg, IDCANCEL); return TRUE; }
    return FALSE;
}

bool PromptText(HWND wnd, const std::wstring& title, const std::wstring& prompt, std::wstring& value) {
    struct Tpl { DLGTEMPLATE dlg; WORD menu, cls, title; } tpl{};
    tpl.dlg.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME;
    tpl.dlg.cx = 190;
    tpl.dlg.cy = 78;
    TextDialogData data{title, prompt, value};
    modalOpen = true;
    auto res = DialogBoxIndirectParamW(moduleInst, &tpl.dlg, wnd, TextDialogProc, reinterpret_cast<LPARAM>(&data));
    modalOpen = false;
    if (res == IDOK) { value = data.value; return true; }
    return false;
}

void OpenFilePicker(HWND wnd, Action action) {
    modalOpen = true;
    wchar_t path[32768]{};
    OPENFILENAMEW ofn{sizeof(ofn)};
    ofn.hwndOwner = wnd;
    ofn.lpstrFile = path;
    ofn.nMaxFile = 32768;
    const bool isSave = (action == Action::ExportSlice || action == Action::MasterExportSlice);
    if (action == Action::ImportAnimFile || action == Action::ImportMasterAnimFile) {
        ofn.lpstrFilter = L"VMD / FBX 動畫\0*.vmd;*.fbx\0VMD (*.vmd)\0*.vmd\0FBX (*.fbx)\0*.fbx\0\0";
        ofn.lpstrDefExt = L"vmd";
        ofn.lpstrTitle = (action == Action::ImportMasterAnimFile)
            ? L(L"選擇主控 (Ryu) VMD 或 FBX 動畫檔", L"Select Master VMD or FBX Animation", L"主操作 (Ryu) 用の VMD / FBX アニメーションを選択")
            : L(L"選擇配角 VMD 或 FBX 動畫檔", L"Select Partner VMD or FBX Animation", L"パートナー用の VMD / FBX アニメーションを選択");
    } else {
        ofn.lpstrFilter = L"GFL2 動畫 JSON\0*.json\0\0";
        ofn.lpstrDefExt = L"json";
        ofn.lpstrTitle = isSave ? L(L"另存動畫片段 JSON", L"Export Clip JSON", L"アニメーションクリップ JSON を保存")
                                : L(L"選擇動畫 JSON", L"Import Animation JSON", L"アニメーション JSON を読み込み");
        if (isSave) wcscpy_s(path, action == Action::MasterExportSlice ? L"gfl2_master_clip.json" : L"gfl2_clip.json");
    }
    ofn.Flags = isSave ? (OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR)
                       : (OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR);
    bool ok = isSave ? (GetSaveFileNameW(&ofn) != FALSE) : (GetOpenFileNameW(&ofn) != FALSE);
    modalOpen = false;
    if (ok && executeCmd) {
        executeCmd({action, 0, 0.f, Utf8(path)});
    }
}

void AddRow(std::wstring label, Action action, int index = 0, float value = 0.f, int depth = 0) {
    Row r;
    r.label = std::move(label);
    r.action = action;
    r.index = index;
    r.value = value;
    r.depth = depth;
    rows.push_back(std::move(r));
}

void AddPairRow(std::wstring left, Action leftAct, std::wstring right, Action rightAct, int leftIdx = 0, int rightIdx = 0, int depth = 0) {
    Row r;
    r.label = std::move(left);
    r.action = leftAct;
    r.index = leftIdx;
    r.paired = true;
    r.rightLabel = std::move(right);
    r.rightAction = rightAct;
    r.rightIndex = rightIdx;
    r.depth = depth;
    rows.push_back(std::move(r));
}

void AddNotice(std::wstring text, int depth = 0) {
    Row r;
    r.label = std::move(text);
    r.notice = true;
    r.depth = depth;
    r.rowHeight = 24;
    rows.push_back(std::move(r));
}

bool AddSection(const std::string& key, const std::wstring& title) {
    bool open = groups[key];
    Row r;
    r.label = (open ? L"▼ " : L"▶ ") + title;
    r.group = key;
    r.title = true;
    r.rowHeight = 40;
    rows.push_back(std::move(r));
    return open;
}

bool AddGroup(const std::string& key, const std::wstring& label, const std::wstring& hint = L"", int depth = 0) {
    bool open = groups[key];
    Row r;
    r.label = (open ? L"－ " : L"＋ ") + label + (hint.empty() ? L"" : (L" · " + hint));
    r.group = key;
    r.depth = depth;
    rows.push_back(std::move(r));
    return open;
}

std::wstring MotionDisplayName(const std::string& id) {
    if (id.empty() || id == "none") return L(L"無", L"None", L"なし");
    if (id == "builtin:raise_left") return L(L"內建測試：舉左手", L"Built-in: Raise Left Arm", L"内蔵テスト：左手を上げる");
    if (id == "builtin:raise_right") return L(L"內建測試：舉右手", L"Built-in: Raise Right Arm", L"内蔵テスト：右手を上げる");
    if (id == "builtin:raise_both") return L(L"內建測試：舉雙手", L"Built-in: Raise Both Arms", L"内蔵テスト：両手を上げる");
    for (const auto& c : snap.clips) {
        if ("clip:" + c.id == id || c.id == id) return Wide(c.name);
    }
    return Wide(id);
}

constexpr int FixedTopHeight = 44 + 34 + 68; // header + actor bar + 2-row page tabs

void BuildRows() {
    rows.clear();
    if (!expanded) return;

    // Row 0: Actor bar (fixed)
    {
        Row r;
        r.isActorBar = true;
        r.rowHeight = 34;
        rows.push_back(std::move(r));
    }
    // Row 1: Page tabs (fixed, 2 rows x 3 tabs)
    {
        Row r;
        r.isPageBar = true;
        r.rowHeight = 68;
        rows.push_back(std::move(r));
    }

    if (currentPage == 0) {
        // Page 0: EAI-style Master & Partner VMD / FBX Animation Import
        if (AddSection("secImport", L(L"匯入 VMD / FBX 動畫", L"Import VMD / FBX Animation", L"VMD / FBX アニメーション読み込み"))) {
            std::wstring impLabel = !snap.selectedActorName.empty() ? Wide(snap.selectedActorName)
                                  : !snap.importTargetId.empty() ? Wide(snap.importTargetId)
                                  : L(L"請選擇角色", L"Select Character", L"キャラを選択");
            AddRow(std::wstring(L(L"互動目標角色（母模型）：", L"Partner Target (Base): ", L"対象キャラ（ベース）：")) + impLabel + L" ▼",
                   Action::ImportSelectTarget);
            AddPairRow(
                snap.importing ? L(L"匯入中…", L"Importing…", L"読込中…") : L(L"導入主控 FBX / VMD", L"Import Master FBX/VMD", L"主操作 FBX/VMD 読込"),
                Action::ImportMasterAnimFile,
                L(L"導入主控 JSON", L"Import Master JSON", L"主操作 JSON 読込"),
                Action::ImportMasterAnimJson);
            rows.back().leftDisabled = snap.importing;
            AddPairRow(
                snap.importing ? L(L"匯入中…", L"Importing…", L"読込中…") : L(L"導入配角 FBX / VMD", L"Import Partner FBX/VMD", L"パートナー FBX/VMD 読込"),
                Action::ImportAnimFile,
                L(L"導入配角 JSON", L"Import Partner JSON", L"パートナー JSON 読込"),
                Action::ImportAnimJson);
            rows.back().leftDisabled = snap.importing || (snap.selectedActorId == 0 && snap.importTargetId.empty());
            AddNotice(L(L"導入主控動畫會自動使用 Ryu MMD 骨架（若尚未生成會自動生成）；導入配角動畫會套用所選母模型。",
                        L"Master import targets Ryu MMD (auto-spawns if needed); Partner import targets the selected Doll.",
                        L"主操作は Ryu MMD ボーンを使用（未生成時は自動生成）。パートナーは選択中の人形を適用します。"));
            AddNotice(L(L"支援 MMD VMD（含日文骨名與足部 IK 解算）與標準 FBX 骨架動畫。",
                        L"Supports MMD VMD (Japanese bones & leg IK) and standard FBX skeletal animations.",
                        L"MMD VMD（日本語ボーン・足 IK 対応）と標準 FBX アニメーションに対応。"));
        }
        if (AddSection("secMasterLibrary", L(L"主控動畫列表 (Ryu)", L"Master Animation List (Ryu)", L"主操作アニメ一覧 (Ryu)"))) {
            int num = 0;
            for (int i = 0; i < int(snap.clips.size()); ++i) {
                if (snap.clips[i].actor != 0) continue;
                Row r;
                r.label = std::to_wstring(++num) + L". " + Wide(snap.clips[i].name) + L" (" + Seconds(snap.clips[i].duration) + L"s)";
                r.action = Action::MasterSelectMotion;
                r.key = "clip:" + snap.clips[i].id;
                r.index = i;
                r.isClipRow = true;
                rows.push_back(std::move(r));
            }
            if (num == 0) {
                AddNotice(L(L"尚未導入主控動畫（請按上方「導入主控 FBX / VMD」）。",
                            L"No master clips imported yet.",
                            L"主操作アニメが未読込です（上のボタンから読み込んでください）。"));
            }
        }
        if (AddSection("secLibrary", L(L"互動動畫列表（配角）", L"Partner Animation List", L"パートナーアニメ一覧"))) {
            int num = 0;
            for (int i = 0; i < int(snap.clips.size()); ++i) {
                if (snap.clips[i].actor == 0) continue;
                Row r;
                r.label = std::to_wstring(++num) + L". " + Wide(snap.clips[i].name) + L" (" + Seconds(snap.clips[i].duration) + L"s)";
                r.action = Action::SelectMotion;
                r.key = "clip:" + snap.clips[i].id;
                r.index = i;
                r.isClipRow = true;
                rows.push_back(std::move(r));
            }
            if (num == 0) {
                AddNotice(L(L"尚未導入配角動畫（可在「動畫與配對」先用內建舉手測試骨架）。",
                            L"No partner clips imported yet.",
                            L"パートナーアニメが未読込です（「アニメ/ペア」の内蔵テストも利用可能）。"));
            }
        }
    } else if (currentPage == 1) {
        // Page 1: Exact EAI Layout (校準模式 + 互動預設)
        auto buildCalBlock = [&](bool isMaster) {
            const float dur = isMaster ? snap.masterDuration : snap.duration;
            const float curT = isMaster ? snap.masterTime : snap.time;
            const float rStart = isMaster ? snap.masterRangeStart : snap.rangeStart;
            const float rEnd = isMaster ? snap.masterRangeEnd : snap.rangeEnd;
            const bool isLoop = isMaster ? snap.masterLoop : snap.loop;
            const bool isPaused = isMaster ? snap.masterPaused : snap.paused;
            const bool isRangeLoop = isMaster ? snap.masterRangeLoop : snap.rangeLoop;
            const float spdVal = isMaster ? snap.masterSpeed : snap.speed;
            const std::string& mot = isMaster ? snap.masterMotion : snap.selectedMotion;

            AddRow(std::wstring(L(L"選擇動畫：", L"Animation: ", L"アニメ選択：")) + MotionDisplayName(mot) + L" ▼",
                   isMaster ? Action::MasterSelectMotion : Action::SelectMotion, -1, 0.f, 1);
            AddPairRow(
                isLoop ? L(L"☑ 循環校準動畫", L"☑ Loop", L"☑ ループ再生") : L(L"☐ 循環校準動畫", L"☐ Loop", L"☐ ループ再生"),
                isMaster ? Action::MasterToggleLoop : Action::ToggleLoop,
                snap.syncAnimations ? L(L"☑ 同步主控／配角動畫", L"☑ Sync Master/Partner", L"☑ 主操作／パートナー同期")
                                    : L(L"☐ 同步主控／配角動畫", L"☐ Sync Master/Partner", L"☐ 主操作／パートナー同期"),
                Action::SyncAnimations, 0, 0, 1);
            AddPairRow(L(L"播放動畫", L"Play Animation", L"再生"), isMaster ? Action::MasterPlay : Action::PlayMotion,
                       L(L"停止動畫", L"Stop Animation", L"停止"), isMaster ? Action::MasterStop : Action::StopMotion, 0, 0, 1);
            {
                Row spd;
                spd.label = L(L"播放速度 (倍)", L"Speed (x)", L"再生速度 (倍)");
                spd.slider = true;
                spd.action = isMaster ? Action::MasterSetSpeed : Action::SetSpeed;
                spd.value = spdVal;
                spd.low = 0.2f;
                spd.high = 2.0f;
                spd.step = 0.1f;
                spd.depth = 1;
                rows.push_back(std::move(spd));
            }
            if (dur > 0.f) {
                AddRow(L(L"繼續／暫停播放時間軸", L"Resume / Pause Timeline", L"再開／一時停止"),
                       isMaster ? Action::MasterTogglePause : Action::TogglePause, 0, 0.f, 1);
                Row tl;
                tl.slider = true;
                tl.action = isMaster ? Action::MasterSeekTime : Action::SeekTime;
                tl.value = curT;
                tl.low = 0.f;
                tl.high = std::max(0.2f, dur);
                tl.step = 1.f / 30.f;
                tl.depth = 1;
                rows.push_back(std::move(tl));

                AddPairRow(L(L"前一格", L"Prev Frame", L"前のフレーム"), isMaster ? Action::MasterStepFrame : Action::StepFrame,
                           L(L"後一格", L"Next Frame", L"次のフレーム"), isMaster ? Action::MasterStepFrame : Action::StepFrame, -1, 1, 1);

                if (AddGroup(isMaster ? "grpMasterTrim" : "grpTrim", L(L"動畫裁剪", L"Trim Clip", L"トリミング"), L"", 1)) {
                    AddPairRow(std::wstring(L(L"標記起點：", L"Start: ", L"開始点：")) + Seconds(rStart),
                               isMaster ? Action::MasterMarkIn : Action::MarkIn,
                               std::wstring(L(L"標記終點：", L"End: ", L"終了点：")) + Seconds(rEnd),
                               isMaster ? Action::MasterMarkOut : Action::MarkOut, 0, 0, 2);
                    AddNotice(std::wstring(L(L"區間長度：", L"Length: ", L"区間長さ：")) + Seconds(std::max(0.f, rEnd - rStart)) + L(L" 秒", L" s", L" 秒"), 2);
                    AddPairRow(isRangeLoop ? L(L"☑ 區間循環", L"☑ Range Loop", L"☑ 区間ループ") : L(L"☐ 區間循環", L"☐ Range Loop", L"☐ 区間ループ"),
                               isMaster ? Action::MasterToggleRangeLoop : Action::ToggleRangeLoop,
                               L(L"重設區間", L"Reset Range", L"区間リセット"),
                               isMaster ? Action::MasterResetRange : Action::ResetRange, 0, 0, 2);
                    AddPairRow(L(L"保存動畫", L"Save Clip", L"クリップ保存"), isMaster ? Action::MasterSaveSlice : Action::SaveSlice,
                               L(L"另存動畫片段", L"Export Clip", L"JSON 書き出し"), isMaster ? Action::MasterExportSlice : Action::ExportSlice, 0, 0, 2);
                }
            } else if (isMaster) {
                AddNotice(L(L"尚未選擇主控動畫（請先在「動畫匯入」導入主控 FBX / VMD）。",
                            L"No master clip selected.",
                            L"主操作アニメが未選択です（「読込」から導入してください）。"), 1);
            }
            (void)isPaused;
        };

        if (AddSection("secCalibration", L(L"校準模式", L"Calibration Mode", L"キャリブレーション"))) {
            if (AddGroup("grpPairList", L(L"已配對動畫", L"Paired Animations", L"ペア一覧"),
                         std::to_wstring(snap.pairs.size()) + L(L" 組", L" items", L" 件"))) {
                if (snap.pairs.empty()) {
                    AddNotice(L(L"尚未建立配對動畫", L"No paired animations yet", L"ペアアニメはまだありません"), 1);
                } else {
                    for (int i = 0; i < int(snap.pairs.size()); ++i) {
                        Row r;
                        r.label = (snap.pairs[i].id == snap.selectedPairId ? L"● " : L"○ ") + Wide(snap.pairs[i].name);
                        r.key = snap.pairs[i].id;
                        r.index = i;
                        r.isPairListRow = true;
                        r.action = Action::PairSelect;
                        r.depth = 1;
                        rows.push_back(std::move(r));
                    }
                }
            }
            if (AddGroup("grpPartnerCal", L(L"配角動畫校準", L"Partner Calibration", L"パートナー調整"))) buildCalBlock(false);
            if (AddGroup("grpMasterCal", L(L"主控動畫校準", L"Master Calibration", L"主操作アニメ調整"))) buildCalBlock(true);

            AddPairRow(
                L(L"匯出成配對動畫", L"Export Paired", L"ペアとして登録"), Action::PairCreate,
                snap.selectedPairHasRole ? L(L"更新當前角色參數", L"Update Role Params", L"現在キャラの調整を更新")
                                         : L(L"新增支援當前角色", L"Add Current Role", L"現在キャラを追加"),
                Action::PairUpdateRole);
            rows.back().rightDisabled = snap.selectedPairId.empty();
            AddNotice(snap.selectedPairId.empty() ? L(L"尚未選擇配對動畫", L"No paired animation selected", L"ペアアニメ未選択")
                                                  : L(L"已選擇配對動畫", L"Paired animation selected", L"ペアアニメ選択中"));
            AddNotice(L(L"播放：骨架設定即時套用；停止：還原角色並保留參數。",
                        L"Play applies bone offsets live; Stop restores pose.",
                        L"再生でボーン設定をリアルタイム適用／停止で元に戻して設定を保持。"));
            AddNotice(L(L"時間軸：拖曳後暫停；每格 1/30 秒。",
                        L"Timeline pauses on drag; 1/30s per frame.",
                        L"シークバー操作で一時停止・1フレーム = 1/30秒。"));
        }

        if (AddSection("secAttach", L(L"陰莖吸附 (Ryu)", L"Penis Attachment (Ryu)", L"ペニス吸着 (Ryu)"))) {
            const wchar_t* targetLabels[5]{
                L(L"關閉", L"Off", L"オフ"),
                L(L"嘴部", L"Mouth", L"口"),
                L(L"骨盆", L"Pelvis", L"骨盤"),
                L(L"左手", L"Left Hand", L"左手"),
                L(L"右手", L"Right Hand", L"右手")
            };
            int curT = std::clamp(snap.attachTarget, 0, 4);
            AddRow(std::wstring(L(L"吸附目標：", L"Target: ", L"吸着対象：")) + targetLabels[curT] + L" ▼",
                   Action::AttachSetTarget, -1);
            AddNotice(std::wstring(L(L"狀態：", L"Status: ", L"状態：")) + Wide(snap.attachStatus));
            if (curT > 0) {
                const auto& off = snap.attachOffsets[size_t(curT - 1)];
                const wchar_t* axisLabels[3]{
                    L(L"左右偏移 X (cm)", L"Offset X (cm)", L"左右オフセット X (cm)"),
                    L(L"上下偏移 Y (cm)", L"Offset Y (cm)", L"上下オフセット Y (cm)"),
                    L(L"前後偏移 Z (cm)", L"Offset Z (cm)", L"前後オフセット Z (cm)")
                };
                const float limits[3]{5.f, 10.f, 10.f};
                for (int axis = 0; axis < 3; ++axis) {
                    Row sl;
                    sl.label = axisLabels[axis];
                    sl.slider = true;
                    sl.action = Action::AttachSetOffset;
                    sl.index = axis;
                    sl.value = off[size_t(axis)];
                    sl.low = -limits[axis];
                    sl.high = limits[axis];
                    sl.step = 0.2f;
                    sl.depth = 1;
                    rows.push_back(std::move(sl));
                }
                AddRow(L(L"重設目前目標偏移", L"Reset Target Offset", L"現在のオフセットをリセット"),
                       Action::AttachResetOffset, 0, 0.f, 1);
            }
            AddNotice(L(L"使用內建 Ryu MMD 骨架直接追蹤，可隨配對動畫一併儲存。",
                        L"Drives bundled Ryu MMD shaft bones directly; saved with paired presets.",
                        L"内蔵 Ryu MMD のボーンを直接追従します。ペア設定と一緒に保存されます。"));
        }

        if (AddSection("secSound", L(L"互動聲音設定", L"Interaction Audio", L"インタラクション音声"))) {
            const wchar_t* voiceLabels[3]{
                L(L"關閉 (Off)", L"Off", L"オフ (Off)"),
                L(L"輕柔 (Light)", L"Light", L"ライト (Light)"),
                L(L"深沉 (Deep)", L"Deep", L"ディープ (Deep)")
            };
            int curV = std::clamp(snap.soundVoice, 0, 2);
            AddRow(std::wstring(L(L"人聲類型：", L"Voice Style: ", L"ボイス種類：")) + voiceLabels[curV] + L" ▼",
                   Action::SoundSelectVoice, -1);

            const wchar_t* volLabels[4]{
                L(L"撞擊音量 (%)", L"Impact Volume (%)", L"接触音量 (%)"),
                L(L"口交水聲 (%)", L"Mouth Wet Volume (%)", L"口交水音 (%)"),
                L(L"高潮音效 (%)", L"Climax SFX (%)", L"絶頂効果音 (%)"),
                L(L"人聲音量 (%)", L"Voice Volume (%)", L"ボイス音量 (%)")
            };
            const int volVals[4]{snap.soundImpact, snap.soundWet, snap.soundClimax, snap.soundVoiceVol};
            for (int vi = 0; vi < 4; ++vi) {
                Row sl;
                sl.label = volLabels[vi];
                sl.slider = true;
                sl.action = Action::SoundSetVolume;
                sl.index = vi;
                sl.value = float(volVals[vi]);
                sl.low = 0.f;
                sl.high = 100.f;
                sl.step = 5.f;
                sl.depth = 1;
                rows.push_back(std::move(sl));
            }
            {
                Row sl;
                sl.label = L(L"高潮閾值 (倍)", L"Climax Threshold (x)", L"絶頂しきい値 (倍)");
                sl.slider = true;
                sl.action = Action::SoundSetThreshold;
                sl.value = snap.soundThreshold;
                sl.low = 0.5f;
                sl.high = 2.0f;
                sl.step = 0.1f;
                sl.depth = 1;
                rows.push_back(std::move(sl));
            }
            AddRow(snap.soundAutoClimax
                       ? L(L"☑ 無插入自動累積高潮與呻吟", L"☑ Auto Climax/Moan Without Insert", L"☑ 挿入なしで自動絶頂・喘ぎ")
                       : L(L"☐ 無插入自動累積高潮與呻吟", L"☐ Auto Climax/Moan Without Insert", L"☐ 挿入なしで自動絶頂・喘ぎ"),
                   Action::SoundToggleAutoClimax, 0, 0.f, 1);
            int pct = std::clamp(int(std::lround(snap.pleasureProgress * 100.f)), 0, 100);
            std::wstring meterText = snap.pleasureInBurst
                ? std::wstring(L(L"狀態：高潮爆發中 (100%)", L"Status: Climax Burst (100%)", L"状態：絶頂中 (100%)"))
                : (std::wstring(L(L"快感累積：", L"Pleasure Gauge: ", L"快感ゲージ：")) + std::to_wstring(pct) + L"%");
            AddNotice(meterText, 1);
        }

        if (AddSection("secPresets", L(L"互動預設", L"Interaction Presets", L"インタラクションプリセット"))) {
            AddRow(snap.allowReuse ? L(L"☑ 啟用角色動畫互用", L"☑ Allow Cross-Character Reuse", L"☑ 他キャラでのアニメ流用を許可")
                                   : L(L"☐ 啟用角色動畫互用", L"☐ Allow Cross-Character Reuse", L"☐ 他キャラでのアニメ流用を許可"), Action::PairToggleReuse);
            AddRow(std::wstring(L(L"選擇插槽：小鍵盤 ", L"Slot: Numpad ", L"スロット選択：テンキー ")) + std::to_wstring(selectedSlot + 1) +
                       L(L"（點擊切換）", L" (click to cycle)", L"（クリックで切替）"),
                   Action::SlotTrigger, -1);
            const auto& slot = snap.slots[selectedSlot];
            AddRow(std::wstring(L(L"已配對動畫：", L"Paired Animation: ", L"割り当て済みペア：")) +
                       (slot.enabled ? Wide(slot.pairName) : L(L"未設定", L"Empty", L"未設定")) + L" ▼",
                   Action::SlotAssign, selectedSlot);
            AddRow(L(L"開始／停止互動", L"Start / Stop Interaction", L"開始／停止"), Action::SlotTrigger, selectedSlot);
            AddRow(L(L"保存設定", L"Save Settings", L"設定を保存"), Action::SavePresets);

            if (AddGroup("grpSlotList", L(L"九組預設列表", L"Numpad 1-9 Presets", L"テンキー 1-9 一覧"),
                         L(L"開始／停止", L"Start/Stop", L"開始／停止"))) {
                for (int i = 0; i < 9; ++i) {
                    const auto& s = snap.slots[i];
                    std::wstring tag = (snap.activeSlot == i) ? L(L" [播放中]", L" [Playing]", L" [再生中]")
                                     : (s.enabled ? L(L" [開始／停止]", L" [Start/Stop]", L" [開始／停止]")
                                                  : L(L" [空白]", L" [Empty]", L" [空き]"));
                    AddRow(L(L"小鍵盤 ", L"Numpad ", L"テンキー ") + std::to_wstring(i + 1) + L" " +
                               (s.enabled ? Wide(s.pairName) : L(L"未設定", L"Empty", L"未設定")) + tag,
                           Action::SlotTrigger, i, 0.f, 1);
                }
            }
            AddNotice(L(L"小鍵盤 1～9 觸發已設定插槽，需開啟 Num Lock。",
                        L"Press Numpad 1-9 with Num Lock on to trigger slots.",
                        L"Num Lock をオンにしてテンキー 1～9 でスロットを再生・停止できます。"));
        }
    } else if (currentPage == 2) {
        // Page 2: Skeleton Scan & Bone Adjustments (Partner + Master Ryu)
        auto buildBoneTree = [&](const std::vector<BoneInfo>& list, const std::string& idPrefix, Action setAct) {
            std::vector<std::string> categories;
            for (const auto& b : list) {
                if (std::find(categories.begin(), categories.end(), b.group) == categories.end()) {
                    categories.push_back(b.group);
                }
            }
            for (const auto& cat : categories) {
                if (!AddGroup(idPrefix + "Cat_" + cat, Wide(cat), L"", 1)) continue;
                for (const auto& b : list) {
                    if (b.group != cat) continue;
                    std::wstring nodeName = (b.name == "@root") ? L(L"整個人物（模型根節點）", L"Character Root (@root)", L"キャラ全体 (ルート @root)") : Wide(b.name);
                    if (!AddGroup(idPrefix + "Node_" + b.key, nodeName, L(L"9 參數", L"9 params", L"9項目"), 2)) continue;
                    const bool isRoot = (b.key == "@root");
                    for (int f = 0; f < 9; ++f) {
                        Row r;
                        r.slider = true;
                        r.action = setAct;
                        r.index = f;
                        r.key = b.key;
                        r.value = b.values[f];
                        r.depth = 3;
                        r.low = f < 3 ? (isRoot ? -300.f : -100.f) : f < 6 ? -180.f : 0.1f;
                        r.high = f < 3 ? (isRoot ? 300.f : 100.f) : f < 6 ? 180.f : 3.0f;
                        r.step = f < 3 ? 0.1f : f < 6 ? 1.0f : 0.01f;
                        wchar_t axis = L"XYZ"[f % 3];
                        r.label = std::wstring(f < 3 ? L(L"位移 ", L"Pos ", L"位置 ") : f < 6 ? L(L"旋轉 ", L"Rot ", L"回転 ") : L(L"縮放 ", L"Scale ", L"倍率 ")) + axis;
                        rows.push_back(std::move(r));
                    }
                }
            }
        };

        if (AddSection("secBones", L(L"配角骨架調整", L"Partner Skeleton & Bone Offsets", L"パートナーボーン調整"))) {
            AddPairRow(L(L"掃描配角全部骨架", L"Scan Partner Bones", L"全ボーン取得"), Action::ScanBones,
                       L(L"還原配角骨架預設", L"Reset Partner Bones", L"ボーンをリセット"), Action::ResetBones);
            if (snap.bones.empty()) {
                AddNotice(L(L"請先按「掃描配角全部骨架」取得目前配角的完整節點階層。",
                            L"Click 'Scan Partner Bones' to load the active partner skeleton.",
                            L"「全ボーン取得」を押してパートナーの全ボーンを読み込んでください。"));
            } else {
                buildBoneTree(snap.bones, "bone", Action::SetBoneValue);
            }
        }

        if (AddSection("secMasterBones", L(L"主控骨架調整 (Ryu)", L"Master Skeleton (Ryu)", L"主操作ボーン調整 (Ryu)"))) {
            AddPairRow(L(L"掃描主控全部骨架", L"Scan Master Bones", L"主操作ボーン取得"), Action::MasterScanBones,
                       L(L"還原主控骨架預設", L"Reset Master Bones", L"主操作をリセット"), Action::MasterResetBones);
            if (snap.masterBones.empty()) {
                AddNotice(L(L"尚未載入主控骨架（按「掃描主控全部骨架」會自動生成並掃描 Ryu）。",
                            L"No master bones yet. Click 'Scan Master Bones' to spawn/scan Ryu.",
                            L"主操作ボーン未取得（「主操作ボーン取得」で Ryu を自動生成して読み込みます）。"));
            } else {
                buildBoneTree(snap.masterBones, "mbone", Action::MasterSetBoneValue);
            }
        }
    } else if (currentPage == 3) {
        // Page 3: External Models (DollMI / 3DMigoto)
        if (AddSection("secExtModels", L(L"外部模型載入 (DollMI / 3DMigoto)", L"External Models (3DMigoto)", L"外部モデル (DollMI / 3DMigoto)"))) {
            AddPairRow(L(L"重新掃描 Mods", L"Scan Mods", L"Mods 再スキャン"), Action::ExtScan,
                       L(L"重載外型 (F10)", L"Reload (F10)", L"再読込 (F10)"), Action::ExtReloadF10);
            AddPairRow(L(L"保存外型參數", L"Save Params", L"パラメータ保存"), Action::ExtSaveBridge,
                       L(L"停用參數橋接", L"Remove Bridge", L"連携ファイルを削除"), Action::ExtRemoveBridge);
            rows.back().rightDisabled = !snap.extBridgePresent;
            AddNotice(Wide(snap.extStatus));
            AddNotice(L(L"將 3DMigoto 外型放入 Mods 資料夾。切換開關會改名 DISABLED_，按 F10 重載，F6 全開／全關。",
                        L"Place 3DMigoto mods in Mods/. Toggle renames DISABLED_; press F10 to reload, F6 to toggle all.",
                        L"Mods フォルダに 3DMigoto Mod を配置します。切替で DISABLED_ 改名、F10 で再読込・F6 で一括切替。"));
            if (snap.extMods.empty()) {
                AddNotice(L(L"Mods 資料夾目前沒有偵測到含有 .ini 的外部模型。",
                            L"No .ini mods found in Mods/.",
                            L"Mods フォルダ内に .ini を含む外部モデルが見つかりません。"));
            } else {
                for (const auto& mod : snap.extMods) {
                    std::wstring prefix = mod.enabled ? L"☑ " : L"☐ ";
                    std::wstring tag = mod.character.empty() ? L"" : (L" [" + Wide(mod.character) + L"]");
                    AddPairRow(prefix + Wide(mod.name) + tag, Action::ExtToggleMod,
                               mod.controls.empty() ? L(L"無可調參數", L"No vars", L"調整項目なし")
                                                    : (std::to_wstring(mod.controls.size()) + L(L" 個參數", L" vars", L" 項目")),
                               Action::ExtScan, mod.index, -1);
                    rows.back().rightDisabled = true;
                    if (mod.enabled && !mod.controls.empty()) {
                        if (AddGroup("extMod_" + std::to_string(mod.index), Wide(mod.name) + L(L" 參數", L" Params", L" 設定"), L"", 1)) {
                            for (const auto& c : mod.controls) {
                                Row r;
                                r.slider = true;
                                r.action = Action::ExtSetControl;
                                r.index = (mod.index << 16) | (c.controlIndex & 0xFFFF);
                                r.value = c.value;
                                r.low = c.low;
                                r.high = c.high;
                                r.step = c.integer ? 1.f : 0.05f;
                                r.depth = 2;
                                r.label = Wide(c.name) + (c.dirty ? L" *" : L"");
                                rows.push_back(std::move(r));
                            }
                        }
                    }
                }
            }
        }
    } else if (currentPage == 4) {
        // Page 4: Character Spawn, Master Character (Ryu MMD), Skin Binding & Whitelist
        if (!snap.hasConnected) {
            AddNotice(L(L"[請連接遊戲接口] 請先點擊上方「連接遊戲接口」後再使用角色生成功能。",
                        L"[Connect API] Please click \"Connect API\" above before spawning characters.",
                        L"[API 接続が必要です] 先に上の「API 接続」をクリックしてからキャラ生成を使用してください。"));
        }
        if (AddSection("secMaster", L(L"互動主控角色 (Ryu MMD)", L"Master Character (Ryu MMD)", L"主操作キャラクター (Ryu MMD)"))) {
            AddPairRow(L(L"生成主控 (Ryu)", L"Spawn Master (Ryu)", L"主操作を生成 (Ryu)"), Action::SpawnMasterRyu,
                       L(L"移除主控角色", L"Remove Master", L"主操作を削除"), Action::RemoveMasterRyu);
            rows.back().leftDisabled = !snap.hasConnected;
            rows.back().rightDisabled = !snap.masterSpawned;
            AddNotice(snap.hasConnected ? Wide(snap.masterStatus) : L(L"請連接遊戲接口", L"Please connect game API", L"ゲーム API に接続してください"));
        }
        if (AddSection("secSpawn", L(L"角色生成與時裝綁定（自動從磁碟載入）", L"Spawn Character & Skin Binding", L"キャラ生成＆スキン紐付け（自動読込）"))) {
            AddRow(L(L"更新角色清單（記憶體＋磁碟）", L"Refresh Characters (RAM + Disk)", L"キャラ一覧を更新（メモリ＋ディスク）"), Action::SpawnScanTemplates);
            rows.back().disabled = !snap.hasConnected;
            std::string curBase = snap.spawnSelected.empty() ? "" : GflRoster::BaseCharacterKey(snap.spawnSelected);
            std::wstring baseLabel = curBase.empty() ? L(L"請先選擇", L"Select", L"選択してください") : Wide(GflRoster::BaseCharacterLabel(curBase));
            std::wstring skinLabel = snap.spawnSelected.empty() ? L(L"—", L"—", L"—") : Wide(GflRoster::SkinLabel(snap.spawnSelected));
            int skinCount = 0;
            if (!curBase.empty()) {
                for (const auto& r : snap.roster) {
                    if (r.enabled && GflRoster::BaseCharacterKey(r.id) == curBase) ++skinCount;
                }
            }
            AddPairRow(std::wstring(L(L"角色：", L"Char: ", L"キャラ：")) + baseLabel + L" ▼", Action::SpawnSelect,
                       std::wstring(L(L"時裝：", L"Skin: ", L"衣装：")) + skinLabel + L" ▼", Action::SpawnSelectSkin);
            rows.back().rightDisabled = (skinCount <= 1);
            AddPairRow(L(L"生成角色（鏡頭前）", L"Spawn in Front", L"カメラ前に生成"), Action::SpawnCreate,
                       L(L"移到鏡頭正前方", L"Move to Camera", L"カメラ正面へ移動"), Action::SpawnMoveToCamera);
            rows.back().leftDisabled = !snap.hasConnected || snap.spawnSelected.empty();
            rows.back().rightDisabled = snap.spawnedIdentity.empty();
            AddRow(L(L"移除生成角色", L"Remove Spawned Character", L"生成キャラを削除"), Action::SpawnRemove);
            rows.back().disabled = snap.spawnedIdentity.empty();
            AddNotice(snap.hasConnected ? Wide(snap.spawnStatus) : L(L"請連接遊戲接口", L"Please connect game API", L"ゲーム API に接続してください"));
            AddNotice(L(L"右側選擇時裝即自動綁定至該母模型；其他選單只列母模型名稱並依綁定時裝生成。",
                        L"Choosing a skin binds it to the base character; other menus list base names only.",
                        L"右で衣装を選ぶとベースキャラに紐付けられ、他メニューも紐付け済み衣装で生成されます。"));
        }
        if (!snap.modularSlots.empty() &&
            AddSection("secModularParts", L(L"可替換部件（即時切換）", L"Replaceable Parts (Live Switch)", L"換装パーツ（リアルタイム切替）"))) {
            bool hasP2 = false, hasP3 = false;
            for (const auto& sl : snap.modularSlots) {
                for (int v : sl.variants) {
                    if (v == 2) hasP2 = true;
                    if (v == 3) hasP3 = true;
                }
            }
            if (hasP2) {
                AddPairRow(L(L"全部套用 P1", L"All P1", L"すべて P1"), Action::ModularSetAll,
                           L(L"全部套用 P2", L"All P2", L"すべて P2"), Action::ModularSetAll, 1);
                rows.back().rightIndex = 2;
            }
            if (hasP3) {
                AddPairRow(L(L"全部套用 P3", L"All P3", L"すべて P3"), Action::ModularSetAll,
                           L(L"重載部件網格", L"Reload Part Meshes", L"パーツメッシュ再読込"), Action::ModularReloadMeshes, 3);
            } else {
                AddRow(L(L"重載部件網格", L"Reload Part Meshes", L"パーツメッシュ再読込"), Action::ModularReloadMeshes);
            }
            for (size_t si = 0; si < snap.modularSlots.size(); ++si) {
                const auto& sl = snap.modularSlots[si];
                std::wstring vStr = (sl.activeVariant <= 0)
                    ? std::wstring(L(L"隱藏", L"Hidden", L"非表示"))
                    : (L"P" + std::to_wstring(sl.activeVariant));
                std::wstring meshTag = (sl.activeVariant <= 0)
                    ? L""
                    : (sl.loadedVerts > 0 ? (L" ✓") : std::wstring(L(L" (無網格)", L" (0v)", L" (未読込)")));
                std::wstring leftLbl = Wide(sl.label) + L"：" + vStr + meshTag + L" ▼";
                AddPairRow(leftLbl, Action::ModularSelectSlot,
                           L(L"切換下一個", L"Next Variant", L"次へ切替"), Action::ModularCycleSlot, int(si));
                rows.back().rightIndex = int(si);
                rows.back().key = sl.slotKey;
            }
        }
        if (AddSection("secWhitelist", L(L"角色白名單（母模型）", L"Character Whitelist (Base)", L"キャラホワイトリスト（ベース）"))) {
            AddRow(L(L"儲存白名單與時裝綁定", L"Save Whitelist & Bindings", L"ホワイトリスト＆衣装設定を保存"), Action::WhitelistSave);
            std::unordered_map<std::string, bool> seenBase;
            for (size_t ri = 0; ri < snap.roster.size(); ++ri) {
                const auto& r = snap.roster[ri];
                std::string bk = GflRoster::BaseCharacterKey(r.id);
                if (seenBase.contains(bk)) continue;
                seenBase[bk] = true;
                std::wstring mark = r.enabled ? L"☑ " : L"☐ ";
                std::wstring lbl = Wide(GflRoster::BaseCharacterLabel(bk));
                auto bit = snap.skinBindings.find(bk);
                if (bit != snap.skinBindings.end() && !bit->second.empty()) {
                    lbl += L" [" + Wide(GflRoster::SkinLabel(bit->second)) + L"]";
                }
                if (r.loadedInMemory) lbl += L" ★";
                AddRow(mark + lbl, Action::WhitelistToggle, int(ri), 0.f, 1);
                rows.back().key = bk;
            }
        }
    } else if (currentPage == 5) {
        // Page 5: Free Camera
        if (AddSection("secFreecam", L(L"自由相機 (Freecam)", L"Free Camera (Freecam)", L"フリーカメラ (Freecam)"))) {
            AddRow(std::wstring(L(L"啟用／關閉快捷鍵：", L"Toggle Hotkey: ", L"切替ホットキー：")) + HotkeyLabel(snap.freeCamHotkey) + L" ▼", Action::FreeCamHotkey);
            AddRow(snap.freeCamHideUi ? L(L"☑ 啟動相機時隱藏遊戲 UI", L"☑ Hide Game UI in Freecam", L"☑ カメラ中にゲーム UI を非表示")
                                      : L(L"☐ 啟動相機時隱藏遊戲 UI", L"☐ Hide Game UI in Freecam", L"☐ カメラ中にゲーム UI を非表示"), Action::FreeCamHideUi);
            AddPairRow(snap.freeCamEnabled ? L(L"關閉自由相機", L"Disable Freecam", L"フリーカメラ OFF")
                                           : L(L"啟用自由相機", L"Enable Freecam", L"フリーカメラ ON"),
                       Action::FreeCamToggle,
                       L(L"重設相機位置", L"Reset Camera", L"カメラ位置リセット"), Action::FreeCamReset);
            AddNotice(Wide(snap.freeCamStatus));
            AddNotice(L(L"WASD 移動；E 上升／Q 下降；按住滑鼠右鍵拖曳轉動視角；Shift 加速。",
                        L"WASD move; E/Q up/down; Hold RMB to look; Shift to boost.",
                        L"WASD 移動／E 上昇・Q 下降／右ドラッグで視点回転／Shift で加速。"));
            AddNotice(L(L"按快捷鍵或 Esc 關閉並還原遊戲原視角；視窗失去焦點自動關閉。",
                        L"Press hotkey or Esc to restore game camera; auto-closes on focus loss.",
                        L"ホットキーまたは Esc で元のカメラに戻ります（フォーカス喪失で自動終了）。"));
        }
    } else if (currentPage == 6) {
        // Page 6: Facial Expression Panel (ported from EAI, synced with PleasureMeter)
        const wchar_t* gazeNames[5]{
            L(L"正常", L"Normal", L"通常"),
            L(L"翻白眼", L"Roll Up", L"白目"),
            L(L"鬥雞眼", L"Cross-Eye", L"寄り目"),
            L(L"阿黑顏（翻白＋鬥雞）", L"Ahegao (Roll + Cross)", L"アヘ顔（白目＋寄り目）"),
            L(L"迷離（微垂眼）", L"Dazed (Half-Lid)", L"うっとり（半目）")
        };
        const wchar_t* tremorNames[3]{
            L(L"關閉", L"Off", L"オフ"),
            L(L"自動（高潮時）", L"Auto (Climax)", L"自動（絶頂時）"),
            L(L"常開", L"Always On", L"常時オン")
        };
        const wchar_t* browsNames[3]{
            L(L"關閉", L"Off", L"オフ"),
            L(L"自動（隨眼神）", L"Auto (Follow Gaze)", L"自動（視線連動）"),
            L(L"常開", L"Always On", L"常時オン")
        };
        const wchar_t* mouthNames[3]{
            L(L"關閉", L"Off", L"オフ"),
            L(L"微張呼吸", L"Breathing", L"微開呼吸"),
            L(L"高潮張嘴", L"Climax Open", L"絶頂開口")
        };
        const wchar_t* tongueNames[3]{
            L(L"關閉", L"Off", L"オフ"),
            L(L"自動（高潮張嘴時）", L"Auto (Climax Mouth)", L"自動（絶頂開口時）"),
            L(L"常開", L"Always On", L"常時オン")
        };
        const wchar_t* blushNames[3]{
            L(L"關閉", L"Off", L"オフ"),
            L(L"微紅", L"Light", L"微紅"),
            L(L"潮紅", L"Deep", L"潮紅")
        };
        const wchar_t* presetNames[4]{
            L(L"無（預設高潮）", L"None (Default Climax)", L"なし（標準絶頂）"),
            L(L"羞憤忍耐", L"Reluctant Endurance", L"羞憤我慢"),
            L(L"嬌羞愉悅", L"Playful Shyness", L"嬌羞悦楽"),
            L(L"迷離沉淪", L"Dazed Ecstasy", L"迷離恍惚")
        };
        const wchar_t* stageNames[3]{
            L(L"階段 1（前段）", L"Stage 1 (Early)", L"段階 1（序盤）"),
            L(L"階段 2（中段）", L"Stage 2 (Mid)", L"段階 2（中盤）"),
            L(L"階段 3（高潮）", L"Stage 3 (Climax)", L"段階 3（絶頂）")
        };

        if (AddSection("secExprAuto", L(L"互動連動與重置", L"Climax Linkage & Reset", L"絶頂連動・リセット"))) {
            AddPairRow(
                snap.exprAutoLink ? L(L"☑ 互動高潮自動連動", L"☑ Auto-Link Climax", L"☑ 絶頂自動連動")
                                  : L(L"☐ 互動高潮自動連動", L"☐ Auto-Link Climax", L"☐ 絶頂自動連動"),
                Action::ExprAutoLink,
                L(L"重置全部表情", L"Reset All", L"全表情リセット"),
                Action::ExprReset);
            AddRow(std::wstring(L(L"預設高潮表情：", L"Climax Preset: ", L"絶頂プリセット：")) +
                       presetNames[std::clamp(snap.exprClimaxPreset, 0, 3)] + L" ▼",
                   Action::ExprClimaxPreset);
            if (snap.exprClimaxPreset >= 1 && snap.exprClimaxPreset <= 3 && !snap.exprAutoLink) {
                AddRow(std::wstring(L(L"預覽階段：", L"Preview Stage: ", L"プレビュー段階：")) +
                           stageNames[std::clamp(snap.exprPresetStage, 1, 3) - 1] + L" ▼",
                       Action::ExprPresetStage);
            }
            {
                Row sl;
                sl.label = L(L"高潮門檻（倍）", L"Climax Threshold (x)", L"絶頂しきい値（倍）");
                sl.slider = true;
                sl.action = Action::SoundSetThreshold;
                sl.value = snap.soundThreshold;
                sl.low = 0.5f;
                sl.high = 2.0f;
                sl.step = 0.1f;
                rows.push_back(std::move(sl));
            }
            if (snap.exprAutoLink) {
                int pct = int(std::lround(snap.pleasureProgress * 100.f));
                std::wstring st = snap.pleasureInBurst
                    ? L(L"高潮爆發中", L"CLIMAX BURST", L"絶頂バースト中")
                    : (pct > 0 ? L(L"累積中", L"Building", L"蓄積中") : L(L"等待進入", L"Waiting", L"待機中"));
                std::wstring stageSuffix;
                if (snap.exprClimaxPreset != 0 && snap.exprActiveStage > 0) {
                    stageSuffix = std::wstring(L" · ") + L(L"階段 ", L"Stage ", L"段階 ") +
                                  std::to_wstring(snap.exprActiveStage) + L"/3";
                }
                AddNotice(std::wstring(L(L"連動進度：快感 ", L"Sync Progress: Pleasure ", L"連動進捗：快感 ")) +
                          std::to_wstring(pct) + L"% · " + st + stageSuffix);
            }
            AddNotice(Wide(snap.exprStatus));
        }

        if (AddSection("secExprSimple", L(L"簡易表情", L"Simple Expression", L"簡易表情"))) {
            if (AddGroup("grpExprEyes", L(L"眼神與眉毛", L"Eyes & Brows", L"目・眉"), L"", 1)) {
                AddRow(std::wstring(L(L"眼神姿態：", L"Gaze Pose: ", L"視線ポーズ：")) +
                           gazeNames[std::clamp(snap.exprGaze, 0, 4)] + L" ▼",
                       Action::ExprGaze, 0, 0.f, 2);
                AddPairRow(
                    snap.exprPupilShrink ? L(L"☑ 瞳孔失神縮小", L"☑ Pupil Shrink", L"☑ 瞳孔縮小")
                                         : L(L"☐ 瞳孔失神縮小", L"☐ Pupil Shrink", L"☐ 瞳孔縮小"),
                    Action::ExprPupilShrink,
                    snap.exprGazeHold ? L(L"☑ 視線鎖定 HOLD", L"☑ Gaze HOLD", L"☑ 視線固定 HOLD")
                                      : L(L"☐ 視線鎖定 HOLD", L"☐ Gaze HOLD", L"☐ 視線固定 HOLD"),
                    Action::ExprGazeHold, 0, 0, 2);
                AddRow(std::wstring(L(L"眼球微顫：", L"Eye Tremor: ", L"眼球震え：")) +
                           tremorNames[std::clamp(snap.exprTremor, 0, 2)] + L" ▼",
                       Action::ExprTremor, 0, 0.f, 2);
                AddRow(std::wstring(L(L"困擾眉／下眼瞼：", L"Worried Brows: ", L"困り眉／下瞼：")) +
                           browsNames[std::clamp(snap.exprBrows, 0, 2)] + L" ▼",
                       Action::ExprBrows, 0, 0.f, 2);
            }
            if (AddGroup("grpExprMouth", L(L"嘴部與舌頭", L"Mouth & Tongue", L"口・舌"), L"", 1)) {
                AddRow(std::wstring(L(L"喘息張嘴：", L"Panting Mouth: ", L"喘ぎ開口：")) +
                           mouthNames[std::clamp(snap.exprMouth, 0, 2)] + L" ▼",
                       Action::ExprMouth, 0, 0.f, 2);
                AddRow(std::wstring(L(L"伸出舌頭：", L"Tongue Out: ", L"舌出し：")) +
                           tongueNames[std::clamp(snap.exprTongue, 0, 2)] + L" ▼",
                       Action::ExprTongue, 0, 0.f, 2);
            }
            if (AddGroup("grpExprBlush", L(L"臉部紅暈", L"Facial Blush", L"頬の赤らみ"), L"", 1)) {
                AddRow(std::wstring(L(L"臉紅／潮紅：", L"Blush / Flush: ", L"頬染め／潮紅：")) +
                           blushNames[std::clamp(snap.exprBlush, 0, 2)] + L" ▼",
                       Action::ExprBlush, 0, 0.f, 2);
                AddNotice(std::wstring(L(L"偵測到紅暈通道數：", L"Detected blush channels: ", L"検出した赤らみチャンネル数：")) +
                          std::to_wstring(snap.exprBlushChannels) +
                          L(L"（詳細材質與形變清單見 logs\\face_expression_debug.txt）",
                            L" (see logs\\face_expression_debug.txt)",
                            L"（詳細は logs\\face_expression_debug.txt を参照）"));
            }
        }

        if (AddSection("secExprStudio", L(L"表情微調工作台", L"Expression Studio", L"表情調整スタジオ"))) {
            const auto& st = snap.exprStudio;
            const int slotIdx = std::clamp(st.activeSlot, 0, GflExpr::StudioSlotCount - 1);
            const auto& curSlot = st.slots[static_cast<size_t>(slotIdx)];
            const wchar_t* slotNames[9]{
                L(L"1-1 羞憤忍耐 · 階段 1", L"1-1 Reluctant · Stage 1", L"1-1 羞憤我慢 · 段階 1"),
                L(L"1-2 羞憤忍耐 · 階段 2", L"1-2 Reluctant · Stage 2", L"1-2 羞憤我慢 · 段階 2"),
                L(L"1-3 羞憤忍耐 · 階段 3", L"1-3 Reluctant · Stage 3", L"1-3 羞憤我慢 · 段階 3"),
                L(L"2-1 嬌羞愉悅 · 階段 1", L"2-1 Playful · Stage 1", L"2-1 嬌羞悦楽 · 段階 1"),
                L(L"2-2 嬌羞愉悅 · 階段 2", L"2-2 Playful · Stage 2", L"2-2 嬌羞悦楽 · 段階 2"),
                L(L"2-3 嬌羞愉悅 · 階段 3", L"2-3 Playful · Stage 3", L"2-3 嬌羞悦楽 · 段階 3"),
                L(L"3-1 迷離沉淪 · 階段 1", L"3-1 Dazed · Stage 1", L"3-1 迷離恍惚 · 段階 1"),
                L(L"3-2 迷離沉淪 · 階段 2", L"3-2 Dazed · Stage 2", L"3-2 迷離恍惚 · 段階 2"),
                L(L"3-3 迷離沉淪 · 階段 3", L"3-3 Dazed · Stage 3", L"3-3 迷離恍惚 · 段階 3")
            };
            AddPairRow(
                st.previewEnabled ? L(L"☑ 啟用工作台即時預覽", L"☑ Live Studio Preview", L"☑ スタジオ即時プレビュー")
                                  : L(L"☐ 啟用工作台即時預覽", L"☐ Live Studio Preview", L"☐ スタジオ即時プレビュー"),
                Action::ExprStudioTogglePreview,
                L(L"儲存工作台 JSON", L"Save Studio JSON", L"JSON 保存"),
                Action::ExprStudioSave);
            AddPairRow(
                L(L"另存工作台 JSON", L"Export Studio JSON", L"別名で JSON 保存"),
                Action::ExprStudioExport,
                L(L"重新載入 JSON", L"Reload JSON", L"JSON 再読込"),
                Action::ExprStudioReload);
            AddRow(std::wstring(L(L"編輯槽位：", L"Edit Slot: ", L"編集スロット：")) +
                       slotNames[slotIdx] + (curSlot.modified ? L" *" : L"") + L" ▼",
                   Action::ExprStudioSlot);
            AddPairRow(
                L(L"複製當前槽位", L"Copy Slot", L"スロット複製"),
                Action::ExprStudioCopySlot,
                L(L"貼上至此槽位", L"Paste Slot", L"スロット貼付"),
                Action::ExprStudioPasteSlot);
            rows.back().rightDisabled = !st.hasClipboard;
            AddRow(L(L"還原此槽預設值", L"Reset Slot to Default", L"このスロットを初期化"),
                   Action::ExprStudioResetSlot);
            if (!st.savedPath.empty()) {
                AddNotice(std::wstring(L(L"JSON 路徑：", L"JSON Path: ", L"JSON パス：")) + Wide(st.savedPath));
            }
            AddNotice(L(L"提示：開啟即時預覽後拖曳滑桿即可細調；點擊右側數字可鍵盤直輸精確值。",
                        L"Tip: Enable Live Preview to tune sliders; click right value for exact numeric input.",
                        L"ヒント：プレビュー有効で即時調整可能。右の数値クリックで直接入力できます。"));

            auto addStudioSlider = [&](const wchar_t* label, GflExpr::StudioField field,
                                       float val, float lo, float hi, float step, int depth = 2) {
                Row sl;
                sl.label = label;
                sl.slider = true;
                sl.action = Action::ExprStudioTune;
                sl.index = static_cast<int>(field);
                sl.value = val;
                sl.low = lo;
                sl.high = hi;
                sl.step = step;
                sl.depth = depth;
                rows.push_back(std::move(sl));
            };
            using SF = GflExpr::StudioField;

            if (AddGroup("grpStudioLimits", L(L"全域眼骨角度上限", L"Global Eye Bone Limits", L"グローバル眼球角度上限"), L"", 1)) {
                addStudioSlider(L(L"全域翻白眼上限 (°)", L"Global Roll-Up Max (°)", L"白目上限 (°)"),
                                SF::GlobalRollUpDeg, st.globalRollUpDeg, 0.f, 25.f, 0.5f);
                addStudioSlider(L(L"全域鬥雞眼上限 (°)", L"Global Cross-Eye Max (°)", L"寄り目上限 (°)"),
                                SF::GlobalCrossDeg, st.globalCrossDeg, 0.f, 20.f, 0.5f);
                addStudioSlider(L(L"全域迷離下看 (°)", L"Global Dazed Down Max (°)", L"半目下視上限 (°)"),
                                SF::GlobalDownDeg, st.globalDownDeg, 0.f, 20.f, 0.5f);
            }
            if (AddGroup("grpStudioEyes", L(L"眼神與眼瞼細調", L"Eyes & Eyelids", L"視線・まぶた細調"), L"", 1)) {
                addStudioSlider(L(L"眼球上翻（翻白眼）", L"Eye Roll Up", L"眼球上向き（白目）"), SF::GazeUp, curSlot.gazeUp, 0.f, 1.5f, 0.02f);
                addStudioSlider(L(L"眼球內聚（鬥雞眼）", L"Eye Cross Inward", L"眼球内寄せ（寄り目）"), SF::GazeCross, curSlot.gazeCross, -0.5f, 1.5f, 0.02f);
                addStudioSlider(L(L"眼球下垂（迷離）", L"Eye Look Down", L"眼球下向き（うっとり）"), SF::GazeDown, curSlot.gazeDown, 0.f, 1.5f, 0.02f);
                addStudioSlider(L(L"瞳孔縮小", L"Pupil Shrink", L"瞳孔縮小"), SF::PupilShrink, curSlot.shrink, 0.f, 1.2f, 0.02f);
                addStudioSlider(L(L"眼球微顫強度", L"Eye Tremor", L"眼球震え強度"), SF::Tremor, curSlot.tremor, 0.f, 1.5f, 0.02f);
                addStudioSlider(L(L"上眼瞼半閉 (Eyes_Close_Up)", L"Upper Lid Close", L"上まぶた閉じ"), SF::EyeClose, curSlot.eyeClose, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"下眼瞼閉合 (Eyes_Close_Down)", L"Lower Lid Close", L"下まぶた閉じ"), SF::EyeCloseDown, curSlot.eyeCloseDown, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"笑眼／下眼瞼上提 (Eyes_Low_Up)", L"Eye Smile / Lower Lid Lift", L"笑い目／下瞼上げ"), SF::EyeSmile, curSlot.eyeSmile, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"銳利瞇眼／瞪視 (Eyes_In_Down)", L"Sharp Glare / Squint", L"鋭い睨み"), SF::EyeAttack, curSlot.eyeAttack, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"驚訝睜大眼 (Eyes_Suprise)", L"Wide Surprise Eyes", L"驚き見開き"), SF::EyeSurprise, curSlot.eyeSurprise, 0.f, 1.f, 0.02f);
            }
            if (AddGroup("grpStudioBrows", L(L"眉毛細調", L"Eyebrows", L"眉の細調"), L"", 1)) {
                addStudioSlider(L(L"八字困擾眉 (Brow_Out_Down)", L"Worried Brows", L"困り眉"), SF::BrowSad, curSlot.browSad, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"生氣皺眉 (Brow_In_Down)", L"Furrowed Angry Brows", L"怒り眉"), SF::BrowAngry, curSlot.browAngry, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"眉毛上抬 (Brow_Up)", L"Brows Raise", L"眉上げ"), SF::BrowUp, curSlot.browUp, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"眉毛壓低 (Brow_Down)", L"Brows Lower", L"眉下げ"), SF::BrowDown, curSlot.browDown, 0.f, 1.f, 0.02f);
            }
            if (AddGroup("grpStudioMouth", L(L"母音與嘴角細調", L"Mouth Vowels & Corners", L"口形・口角細調"), L"", 1)) {
                addStudioSlider(L(L"母音 A · 張嘴 (Mouth_HappyA)", L"Vowel A (HappyA)", L"母音 A（開口）"), SF::MouthA, curSlot.mouthA, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"母音 I · 咬牙 (Mouth_SmileI)", L"Vowel I (SmileI)", L"母音 I（歯見せ）"), SF::MouthI, curSlot.mouthI, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"母音 U · 嘟嘴 (Mouth_MuaU)", L"Vowel U (MuaU)", L"母音 U（すぼめ）"), SF::MouthU, curSlot.mouthU, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"母音 E · 咧嘴 (Mouth_SurpriseE)", L"Vowel E (SurpriseE)", L"母音 E（広げ）"), SF::MouthE, curSlot.mouthE, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"母音 O · 圓口 (Mouth_AngerO)", L"Vowel O (AngerO)", L"母音 O（丸口）"), SF::MouthO, curSlot.mouthO, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"嘴角上揚 (Mouth_Up)", L"Mouth Corners Up", L"口角上げ"), SF::MouthUp, curSlot.mouthUp, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"嘴角下撇 (Mouth_Down)", L"Mouth Corners Down", L"口角下げ"), SF::MouthDown, curSlot.mouthDown, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"喘息呼吸起伏幅度", L"Breathing Wave Amp", L"呼吸波の振幅"), SF::BreathAmp, curSlot.breathAmp, 0.f, 0.5f, 0.01f);
            }
            if (AddGroup("grpStudioBlush", L(L"臉紅、汗濕與舌頭", L"Blush, Moisture & Tongue", L"頬染め・汗光沢・舌"), L"", 1)) {
                addStudioSlider(L(L"臉部紅暈泛色 (Blush)", L"Facial Blush Tint", L"頬染め強度"), SF::Blush, curSlot.blush, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"臉部出汗／潮濕光澤 (_Moisture)", L"Face Sweat / Gloss (_Moisture)", L"顔の汗・艶 (_Moisture)"), SF::Moisture, curSlot.moisture, 0.f, 1.f, 0.02f);
                addStudioSlider(L(L"伸出舌頭（若有舌頭形變）", L"Tongue Out (if supported)", L"舌出し（対応時）"), SF::Tongue, curSlot.tongue, 0.f, 1.f, 0.02f);
            }
        }
    }

    int viewHeight = std::max(1, panelHeight - FixedTopHeight - 58);
    int total = 0;
    for (size_t i = 2; i < rows.size(); ++i) total += rows[i].rowHeight;
    scrollPos = std::clamp(scrollPos, 0, std::max(0, total - viewHeight));

    int y = 44;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (i == 2) y -= scrollPos;
        rows[i].y = y;
        y += rows[i].rowHeight;
    }
}

int SliderTrackLeft(const Row& r) { return (r.action == Action::SeekTime || r.action == Action::MasterSeekTime) ? (14 + r.depth * 12) : std::min(200, panelWidth / 2 - 16); }
int SliderTrackRight(const Row& r) { return panelWidth - ((r.action == Action::SeekTime || r.action == Action::MasterSeekTime) ? 105 : 74); }
bool HasFineButtons(const Row& r) {
    return r.slider && (r.action == Action::SetBoneValue || r.action == Action::MasterSetBoneValue);
}
constexpr int FineButtonRoom = 26;

int StepButtonHit(const Row& r, int x) {
    if (!HasFineButtons(r)) return 0;
    int l = SliderTrackLeft(r), ri = SliderTrackRight(r);
    if (x >= l && x < l + 22) return -1;
    if (x > ri - 22 && x <= ri) return 1;
    return 0;
}

void PaintPanel(HWND wnd) {
    PAINTSTRUCT ps{};
    HDC dest = BeginPaint(wnd, &ps);
    HDC dc = CreateCompatibleDC(dest);
    HBITMAP bmp = CreateCompatibleBitmap(dest, panelWidth, panelHeight);
    auto oldBmp = SelectObject(dc, bmp);
    SelectObject(dc, fontRegular);
    SetBkMode(dc, TRANSPARENT);

    // Background & Header
    Fill(dc, {0, 0, panelWidth, panelHeight}, RGB(15, 21, 29));
    Fill(dc, {0, 0, panelWidth, 44}, RGB(28, 39, 54));
    Fill(dc, {6, 6, 92, 38}, RGB(43, 62, 86));
    const wchar_t* langPill = (uiLang == 1) ? L"EN ▾" : (uiLang == 2) ? L"日本語 ▾" : L"中文 ▾";
    DrawLabel(dc, langPill, {8, 6, 90, 38}, RGB(249, 174, 108), DT_CENTER);
    DrawLabel(dc, L(L"GAI 面板 (Num0)", L"GAI Panel (Num0)", L"GAI パネル (Num0)"), {100, 0, panelWidth - 10, 44}, RGB(234, 240, 246));

    if (expanded) {
        int saved = SaveDC(dc);
        IntersectClipRect(dc, 0, 44, panelWidth, panelHeight - 58);

        for (int i = 0; i < int(rows.size()); ++i) {
            const auto& r = rows[i];
            if (i == 2) IntersectClipRect(dc, 0, FixedTopHeight, panelWidth, panelHeight - 58);
            if (r.y + r.rowHeight < 44 || r.y > panelHeight - 58) continue;

            if (r.isActorBar) {
                int split = 8 + (panelWidth - 16) / 3;
                Fill(dc, {8, r.y + 2, split - 2, r.y + r.rowHeight - 2},
                     (i == hoverRow && hoverX < split) ? RGB(38, 92, 92) : RGB(22, 57, 60));
                DrawLabel(dc, snap.hasConnected ? L(L"更新角色", L"Refresh", L"更新") : L(L"連接遊戲接口", L"Connect API", L"API 接続"),
                          {12, r.y + 2, split - 6, r.y + r.rowHeight - 2}, RGB(230, 248, 244), DT_CENTER);

                Fill(dc, {split + 2, r.y + 2, panelWidth - 8, r.y + r.rowHeight - 2},
                     (i == hoverRow && hoverX >= split) ? RGB(38, 92, 92) : RGB(22, 57, 60));
                std::wstring actorTxt = snap.selectedActorName.empty()
                    ? (snap.hasConnected ? L(L"角色：請選擇 ▼", L"Actor: Select ▼", L"キャラ：選択 ▼")
                                         : L(L"角色：請先連接 ▼", L"Actor: Connect ▼", L"キャラ：未接続 ▼"))
                    : (std::wstring(L(L"角色：", L"Actor: ", L"キャラ：")) + Wide(snap.selectedActorName) + L" ▼");
                DrawLabel(dc, actorTxt, {split + 10, r.y + 2, panelWidth - 12, r.y + r.rowHeight - 2}, RGB(230, 248, 244));
                continue;
            }

            if (r.isPageBar) {
                const wchar_t* tabs[7]{
                    L(L"動畫匯入", L"Import", L"読込"),
                    L(L"動畫與配對", L"Anim/Pairs", L"アニメ/ペア"),
                    L(L"骨架調整", L"Skeleton", L"ボーン"),
                    L(L"外部模型", L"Ext Mods", L"外部 Mod"),
                    L(L"角色生成", L"Spawn", L"キャラ生成"),
                    L(L"自由相機", L"Freecam", L"カメラ"),
                    L(L"表情面板", L"Expression", L"表情")
                };
                int area = panelWidth - 16;
                for (int t = 0; t < 7; ++t) {
                    int rowIdx = (t < 4) ? 0 : 1;
                    int cols = (rowIdx == 0) ? 4 : 3;
                    int colIdx = (rowIdx == 0) ? t : (t - 4);
                    int l = 8 + colIdx * area / cols, ri = 8 + (colIdx + 1) * area / cols - 3;
                    int top = r.y + (rowIdx == 0 ? 2 : 35);
                    int bot = top + 30;
                    bool hov = (i == hoverRow && hoverX >= l && hoverX <= ri && hoverY >= top && hoverY <= bot);
                    COLORREF bg = (currentPage == t) ? RGB(54, 96, 143) : hov ? RGB(48, 63, 84) : RGB(26, 35, 48);
                    Fill(dc, {l, top, ri, bot}, bg);
                    DrawLabel(dc, tabs[t], {l + 4, top, ri - 4, bot},
                              currentPage == t ? RGB(255, 255, 255) : RGB(200, 215, 232), DT_CENTER);
                }
                continue;
            }

            RECT rowBox{8 + r.depth * 12, r.y, panelWidth - 8, r.y + r.rowHeight - 3};
            COLORREF bg = !r.group.empty() ? RGB(33, 46, 64)
                        : r.notice ? RGB(19, 27, 37)
                        : (i == hoverRow && !r.paired && !r.isPairListRow && !r.isClipRow) ? RGB(50, 66, 88)
                        : RGB(26, 35, 48);
            Fill(dc, rowBox, bg);
            SelectObject(dc, r.title ? fontTitle : r.notice ? fontNote : fontRegular);

            if (r.title) {
                DrawLabel(dc, r.label, {14, r.y, panelWidth - 14, r.y + r.rowHeight - 3}, RGB(249, 174, 108));
            } else if (r.paired) {
                int mid = (rowBox.left + rowBox.right) / 2;
                if (i == hoverRow) {
                    Fill(dc, hoverX < mid ? RECT{rowBox.left, rowBox.top, mid - 2, rowBox.bottom}
                                          : RECT{mid + 2, rowBox.top, rowBox.right, rowBox.bottom}, RGB(50, 66, 88));
                }
                Fill(dc, {mid - 1, rowBox.top, mid + 2, rowBox.bottom}, RGB(15, 21, 29));
                DrawLabel(dc, r.label, {rowBox.left + 8, rowBox.top, mid - 6, rowBox.bottom},
                          (r.disabled || r.leftDisabled) ? RGB(100, 110, 125) : RGB(234, 240, 246));
                DrawLabel(dc, r.rightLabel, {mid + 8, rowBox.top, rowBox.right - 6, rowBox.bottom},
                          (r.disabled || r.rightDisabled) ? RGB(100, 110, 125) : RGB(234, 240, 246));
            } else if (r.isPairListRow) {
                int c1 = rowBox.right - 130, c2 = rowBox.right - 60;
                if (i == hoverRow) {
                    RECT hl = hoverX < c1 ? RECT{rowBox.left, rowBox.top, c1 - 2, rowBox.bottom}
                            : hoverX < c2 ? RECT{c1 + 2, rowBox.top, c2 - 2, rowBox.bottom}
                                          : RECT{c2 + 2, rowBox.top, rowBox.right, rowBox.bottom};
                    Fill(dc, hl, RGB(50, 66, 88));
                }
                DrawLabel(dc, r.label, {rowBox.left + 8, rowBox.top, c1 - 4, rowBox.bottom});
                DrawLabel(dc, L(L"重命名", L"Rename", L"名前変更"), {c1 + 4, rowBox.top, c2 - 4, rowBox.bottom}, RGB(180, 210, 240), DT_CENTER);
                DrawLabel(dc, L(L"刪除", L"Del", L"削除"), {c2 + 4, rowBox.top, rowBox.right - 4, rowBox.bottom}, RGB(245, 140, 140), DT_CENTER);
            } else if (r.isClipRow) {
                int delX = rowBox.right - 64;
                if (i == hoverRow) {
                    Fill(dc, hoverX < delX ? RECT{rowBox.left, rowBox.top, delX - 2, rowBox.bottom}
                                           : RECT{delX + 2, rowBox.top, rowBox.right, rowBox.bottom}, RGB(50, 66, 88));
                }
                DrawLabel(dc, r.label, {rowBox.left + 8, rowBox.top, delX - 4, rowBox.bottom});
                DrawLabel(dc, L(L"刪除", L"Del", L"削除"), {delX + 4, rowBox.top, rowBox.right - 4, rowBox.bottom}, RGB(245, 140, 140), DT_CENTER);
            } else if (r.slider) {
                int trL = SliderTrackLeft(r), trR = SliderTrackRight(r);
                if (r.action != Action::SeekTime && r.action != Action::MasterSeekTime) {
                    DrawLabel(dc, r.label, {rowBox.left + 6, rowBox.top, trL - 4, rowBox.bottom});
                }
                if (HasFineButtons(r)) {
                    RECT minusBox{trL, rowBox.top + 3, trL + 22, rowBox.bottom - 3};
                    RECT plusBox{trR - 22, rowBox.top + 3, trR, rowBox.bottom - 3};
                    Fill(dc, minusBox, RGB(46, 64, 86));
                    Fill(dc, plusBox, RGB(46, 64, 86));
                    DrawLabel(dc, L"−", minusBox, RGB(234, 240, 246), DT_CENTER);
                    DrawLabel(dc, L"+", plusBox, RGB(234, 240, 246), DT_CENTER);
                    trL += FineButtonRoom;
                    trR -= FineButtonRoom;
                }
                int midY = (rowBox.top + rowBox.bottom) / 2;
                Fill(dc, {trL, midY - 2, trR, midY + 2}, RGB(85, 104, 128));
                float frac = std::clamp((r.value - r.low) / std::max(1e-5f, r.high - r.low), 0.f, 1.f);
                int knobX = trL + int((trR - trL) * frac);
                Fill(dc, {knobX - 4, midY - 9, knobX + 4, midY + 9}, RGB(249, 174, 108));

                wchar_t valBuf[48]{};
                if (r.action == Action::SeekTime) {
                    swprintf_s(valBuf, L"%.1f / %.1fs", r.value, snap.duration);
                } else if (r.action == Action::MasterSeekTime) {
                    swprintf_s(valBuf, L"%.1f / %.1fs", r.value, snap.masterDuration);
                } else if (r.step < 0.05f) {
                    swprintf_s(valBuf, L"%.2f", r.value);
                } else {
                    swprintf_s(valBuf, L"%.1f", r.value);
                }
                DrawLabel(dc, valBuf, {SliderTrackRight(r) + 6, rowBox.top, panelWidth - 10, rowBox.bottom}, RGB(210, 224, 240));
            } else {
                DrawLabel(dc, r.label, {rowBox.left + 8, rowBox.top, rowBox.right - 8, rowBox.bottom},
                          r.disabled ? RGB(100, 110, 125) : r.notice ? RGB(158, 178, 196) : RGB(234, 240, 246));
            }
        }
        RestoreDC(dc, saved);

        // Footer status bar
        SelectObject(dc, fontNote);
        Fill(dc, {0, panelHeight - 58, panelWidth, panelHeight}, RGB(19, 27, 37));
        DrawLabel(dc, transientError.empty() ? Wide(snap.status) : transientError,
                  {12, panelHeight - 54, panelWidth - 12, panelHeight - 28}, RGB(234, 240, 246));
        DrawLabel(dc, L(L"Num0／Esc 返回遊戲 · 滾輪捲動 · 點滑桿右方數字可精確輸入",
                        L"Num0/Esc close · Wheel scroll · Click number to type exact value",
                        L"Num0／Esc で閉じる · ホイールでスクロール · 右の数値クリックで直接入力"),
                  {12, panelHeight - 28, panelWidth - 12, panelHeight - 4}, RGB(130, 150, 174));
    }

    BitBlt(dest, 0, 0, panelWidth, panelHeight, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
    EndPaint(wnd, &ps);
}

int HitRow(int y) {
    for (int i = 0; i < int(rows.size()); ++i) {
        int topBound = (i < 2) ? 44 : FixedTopHeight;
        if (y >= topBound && y < panelHeight - 58 && y >= rows[i].y && y < rows[i].y + rows[i].rowHeight - 3)
            return i;
    }
    return -1;
}

void BeginSlider(int idx, int x) {
    if (idx < 0 || idx >= int(rows.size()) || !rows[idx].slider) return;
    const auto& r = rows[idx];
    sliderDrag = SliderState{};
    sliderDrag.active = true;
    sliderDrag.cmd = {r.action, r.index, r.value, r.key};
    sliderDrag.initial = r.value;
    sliderDrag.low = r.low;
    sliderDrag.high = r.high;
    sliderDrag.step = r.step;
    sliderDrag.startX = x;
    int trL = SliderTrackLeft(r) + (HasFineButtons(r) ? FineButtonRoom : 0);
    int trR = SliderTrackRight(r) - (HasFineButtons(r) ? FineButtonRoom : 0);
    sliderDrag.pixels = float(std::max(1, trR - trL));
}

void ApplySlider(float val) {
    if (!sliderDrag.active || !executeCmd) return;
    auto cmd = sliderDrag.cmd;
    cmd.value = val;
    executeCmd(cmd);
    for (auto& r : rows) {
        if (r.slider && r.action == cmd.action && r.index == cmd.index && r.key == cmd.text) {
            r.value = val;
        }
    }
}

constexpr wchar_t MarkerClass[] = L"GFL2.AnimationImporter.AttachmentMarker";
constexpr COLORREF MarkerKeyColor = RGB(1, 0, 1);

LRESULT CALLBACK AttachmentMarkerProc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(wnd, &ps);
        RECT rc{};
        GetClientRect(wnd, &rc);
        Fill(dc, rc, MarkerKeyColor);
        HBRUSH halo = CreateSolidBrush(RGB(15, 44, 27));
        HBRUSH core = CreateSolidBrush(RGB(62, 255, 110));
        HGDIOBJ oldBrush = SelectObject(dc, halo);
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, 0, 0, rc.right, rc.bottom);
        SelectObject(dc, core);
        Ellipse(dc, 2, 2, rc.right - 2, rc.bottom - 2);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(halo);
        DeleteObject(core);
        EndPaint(wnd, &ps);
        return 0;
    }
    return DefWindowProcW(wnd, msg, w, l);
}

void HideAttachmentMarker() {
    if (markerWnd && IsWindow(markerWnd) && IsWindowVisible(markerWnd)) {
        ShowWindow(markerWnd, SW_HIDE);
    }
}

void UpdateAttachmentMarker(const RECT& client, POINT origin) {
    if (!markerWnd || !IsWindow(markerWnd)) return;
    if (!snap.attachMarkerVisible || client.right <= 0 || client.bottom <= 0) {
        HideAttachmentMarker();
        return;
    }
    constexpr int size = 16;
    int sx = origin.x + int(std::lround(snap.attachMarkerX * float(client.right))) - size / 2;
    int sy = origin.y + int(std::lround((1.f - snap.attachMarkerY) * float(client.bottom))) - size / 2;
    SetWindowLongPtrW(markerWnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(ownerWnd));
    SetWindowPos(markerWnd, HWND_TOP, sx, sy, size, size, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(markerWnd, nullptr, FALSE);
}

void Tick(HWND wnd) {
    if (closing || modalOpen) return;
    if (readSnapshot) {
        snap = readSnapshot();
        if (!uiLangSynced && snap.ready) {
            uiLang = (snap.uiLang >= 0 && snap.uiLang <= 2) ? snap.uiLang : 0;
            uiLangSynced = true;
        }
    }

    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    bool ourProc = (pid == GetCurrentProcessId());
    if (!editing && ourProc && fg != wnd && GetAncestor(fg, GA_ROOT) != wnd) {
        HWND root = GetAncestor(fg, GA_ROOT);
        if (IsWindow(root) && IsWindowVisible(root)) ownerWnd = root;
    }

    bool num0Down = (GetAsyncKeyState(VK_NUMPAD0) & 0x8000) != 0;
    bool edge = num0Down && !prevNum0;
    prevNum0 = num0Down;
    if (edge && ourProc && ownerWnd) {
        visible = true;
        SetExpanded(wnd, !expanded);
    }
    if (editing && !ourProc) SetExpanded(wnd, false);

    if (!visible || !ownerWnd || !ourProc || IsIconic(ownerWnd)) {
        if (editing) SetExpanded(wnd, false);
        ShowWindow(wnd, SW_HIDE);
        HideAttachmentMarker();
        return;
    }

    RECT client{};
    POINT origin{};
    if (!GetClientRect(ownerWnd, &client) || !ClientToScreen(ownerWnd, &origin)) {
        HideAttachmentMarker();
        return;
    }
    panelHeight = expanded ? std::max(240, std::min(780, int(client.bottom) - 24)) : 44;
    panelWidth = expanded ? std::max(360, std::min(520, int(client.right) - 24)) : 210;
    SetWindowLongPtrW(wnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(ownerWnd));
    int x = origin.x + std::clamp(int(client.right) - panelWidth - offsetX, 0, std::max(0, int(client.right) - panelWidth));
    int y = origin.y + std::clamp(offsetY, 0, std::max(0, int(client.bottom) - panelHeight));
    SetWindowPos(wnd, HWND_TOP, x, y, panelWidth, panelHeight, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    UpdateAttachmentMarker(client, origin);
    if (editing) {
        ClipCursor(nullptr);
        SetCursor(LoadCursorW(nullptr, MAKEINTRESOURCEW(32512)));
    }
    BuildRows();
    InvalidateRect(wnd, nullptr, FALSE);
}

LRESULT CALLBACK PanelProc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    switch (msg) {
    case WM_MOUSELEAVE:
        hoverRow = -1; hoverX = -1; hoverY = -1;
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEACTIVATE:
        return editing ? MA_ACTIVATE : MA_NOACTIVATE;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE && editing) { SetExpanded(wnd, false); Tick(wnd); }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: PaintPanel(wnd); return 0;
    case WM_TIMER: Tick(wnd); return 0;
    case WM_MOUSEMOVE:
        if (dragSliderRow >= 0) {
            ApplySlider(sliderDrag.ValueAt(x));
            InvalidateRect(wnd, nullptr, FALSE);
        } else if (draggingHeader) {
            POINT pt{};
            GetCursorPos(&pt);
            if (std::abs(pt.x - dragOrigin.x) + std::abs(pt.y - dragOrigin.y) > 2) headerMoved = true;
            offsetX -= pt.x - dragOrigin.x;
            offsetY += pt.y - dragOrigin.y;
            dragOrigin = pt;
            Tick(wnd);
        } else {
            hoverRow = HitRow(y); hoverX = x; hoverY = y;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, wnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(wnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN:
        mouseCaptured = true;
        if (y < 44 && x < 96) {
            mouseCaptured = false;
            HMENU menu = CreatePopupMenu();
            if (menu) {
                AppendMenuW(menu, MF_STRING | (uiLang == 0 ? MF_CHECKED : 0), 1, L"中文（繁體）");
                AppendMenuW(menu, MF_STRING | (uiLang == 1 ? MF_CHECKED : 0), 2, L"English");
                AppendMenuW(menu, MF_STRING | (uiLang == 2 ? MF_CHECKED : 0), 3, L"日本語");
                POINT pt{8, 40};
                ClientToScreen(wnd, &pt);
                auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                DestroyMenu(menu);
                if (chosen >= 1 && chosen <= 3) {
                    uiLang = int(chosen - 1);
                    uiLangSynced = true;
                    if (executeCmd) executeCmd({Action::UiLangSet, uiLang});
                    BuildRows();
                    InvalidateRect(wnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        if (y < 44) {
            draggingHeader = true;
            headerMoved = false;
            GetCursorPos(&dragOrigin);
        } else {
            int i = HitRow(y);
            pressedRow = i;
            if (i >= 0 && rows[i].slider) {
                int stepDir = StepButtonHit(rows[i], x);
                if (stepDir != 0) {
                    BeginSlider(i, x);
                    ApplySlider(std::clamp(sliderDrag.initial + stepDir * 0.1f, sliderDrag.low, sliderDrag.high));
                    sliderDrag.active = false;
                    pressedRow = -1;
                    InvalidateRect(wnd, nullptr, FALSE);
                    return 0;
                }
                int trL = SliderTrackLeft(rows[i]) + (HasFineButtons(rows[i]) ? FineButtonRoom : 0);
                int trR = SliderTrackRight(rows[i]) - (HasFineButtons(rows[i]) ? FineButtonRoom : 0);
                if (x >= trL - 6 && x <= trR + 6) {
                    dragSliderRow = i;
                    BeginSlider(i, x);
                    float frac = std::clamp(float(x - trL) / std::max(1, trR - trL), 0.f, 1.f);
                    float v = std::round((sliderDrag.low + frac * (sliderDrag.high - sliderDrag.low)) / sliderDrag.step) * sliderDrag.step;
                    sliderDrag.initial = std::clamp(v, sliderDrag.low, sliderDrag.high);
                    sliderDrag.startX = x;
                    ApplySlider(sliderDrag.initial);
                }
            }
        }
        SetCapture(wnd);
        return 0;
    case WM_LBUTTONUP: {
        mouseCaptured = false;
        bool wasDrag = draggingHeader;
        draggingHeader = false;
        dragSliderRow = -1;
        sliderDrag.active = false;
        ReleaseCapture();

        if (y < 44) {
            if (wasDrag && !headerMoved) { SetExpanded(wnd, !expanded); Tick(wnd); }
            return 0;
        }
        int i = HitRow(y);
        if (i < 0 || i != pressedRow || rows[i].notice || rows[i].disabled) return 0;
        auto row = rows[i];

        if (row.slider) {
            if (x >= SliderTrackRight(row)) {
                wchar_t buf[32]{};
                swprintf_s(buf, L"%.2f", row.value);
                std::wstring valStr = buf;
                if (PromptText(wnd, row.label, L(L"輸入精確數值：", L"Enter exact value:", L"数値を入力："), valStr)) {
                    try {
                        float v = std::clamp(std::stof(valStr), row.low, row.high);
                        if (executeCmd) executeCmd({row.action, row.index, v, row.key});
                    } catch (...) {}
                }
                Tick(wnd);
            }
            return 0;
        }

        if (row.isActorBar) {
            int split = 8 + (panelWidth - 16) / 3;
            if (x < split) {
                if (executeCmd) executeCmd({Action::ScanActors});
            } else {
                HMENU menu = CreatePopupMenu();
                if (menu) {
                    for (size_t k = 0; k < snap.actors.size(); ++k) {
                        std::wstring label = Wide(snap.actors[k].name) + (snap.actors[k].hasSkinnedMesh ? L" ★" : L"");
                        AppendMenuW(menu, MF_STRING | (snap.actors[k].id == snap.selectedActorId ? MF_CHECKED : 0), k + 1, label.c_str());
                    }
                    if (snap.actors.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L(L"尚無角色，請先點掃描", L"No actors; click Scan", L"キャラ未取得。まず更新を押してください"));
                    POINT pt{split + 2, row.y + row.rowHeight};
                    ClientToScreen(wnd, &pt);
                    auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                    DestroyMenu(menu);
                    if (chosen > 0 && chosen <= snap.actors.size() && executeCmd) {
                        executeCmd({Action::SelectActor, snap.actors[chosen - 1].id, 0.f, snap.actors[chosen - 1].name});
                    }
                }
            }
            Tick(wnd);
            return 0;
        }

        if (row.isPageBar) {
            int area = panelWidth - 16;
            int rowIdx = (y >= row.y + 35) ? 1 : 0;
            int cols = (rowIdx == 0) ? 4 : 3;
            int col = std::clamp((x - 8) * cols / std::max(1, area), 0, cols - 1);
            currentPage = (rowIdx == 0) ? col : (4 + col);
            if (currentPage == 3 && executeCmd) executeCmd({Action::ExtScan});
            scrollPos = 0;
            BuildRows();
            InvalidateRect(wnd, nullptr, FALSE);
            return 0;
        }

        if (!row.group.empty()) {
            groups[row.group] = !groups[row.group];
            BuildRows();
            InvalidateRect(wnd, nullptr, FALSE);
            return 0;
        }

        if (row.isPairListRow) {
            int rightEdge = panelWidth - 8;
            int c1 = rightEdge - 130, c2 = rightEdge - 60;
            if (x < c1) {
                if (executeCmd) executeCmd({Action::PairSelect, 0, 0.f, row.key});
            } else if (x < c2) {
                std::wstring name = Wide(snap.pairs[row.index].name);
                if (PromptText(wnd, L(L"重新命名配對", L"Rename Pair", L"ペア名を変更"), L(L"輸入新名稱：", L"New name:", L"新しい名前："), name) && executeCmd) {
                    executeCmd({Action::PairRename, 0, 0.f, row.key, Utf8(name)});
                }
            } else {
                if (executeCmd) executeCmd({Action::PairDelete, 0, 0.f, row.key});
            }
            Tick(wnd);
            return 0;
        }

        if (row.isClipRow) {
            int delX = panelWidth - 8 - 64;
            if (x >= delX) {
                if (executeCmd) executeCmd({Action::DeleteClip, 0, 0.f, snap.clips[row.index].id});
            } else {
                if (executeCmd) executeCmd({row.action, 0, 0.f, row.key});
                currentPage = 1;
            }
            Tick(wnd);
            return 0;
        }

        Action act = row.action;
        int idx = row.index;
        if (row.paired) {
            int mid = (8 + row.depth * 12 + panelWidth - 8) / 2;
            if (x < mid) {
                if (row.leftDisabled) return 0;
            } else {
                if (row.rightDisabled) return 0;
                act = row.rightAction;
                idx = row.rightIndex;
            }
        }

        if (act == Action::ImportAnimFile || act == Action::ImportAnimJson || act == Action::ExportSlice ||
            act == Action::ImportMasterAnimFile || act == Action::ImportMasterAnimJson || act == Action::MasterExportSlice) {
            OpenFilePicker(wnd, act);
        } else if (act == Action::SaveSlice || act == Action::MasterSaveSlice) {
            std::wstring name = (act == Action::MasterSaveSlice) ? L"新主控片段" : L"新動畫片段";
            if (PromptText(wnd, L(L"保存動畫片段", L"Save Clip Slice", L"クリップ保存"), L(L"片段名稱：", L"Slice name:", L"クリップ名："), name) && executeCmd) {
                executeCmd({act, 0, 0.f, Utf8(name)});
            }
        } else if (act == Action::SelectMotion && idx == -1) {
            HMENU menu = CreatePopupMenu();
            std::vector<std::pair<std::string, std::wstring>> choices{
                {"builtin:raise_left", L(L"內建測試：舉左手", L"Built-in: Raise Left Arm", L"内蔵テスト：左手を上げる")},
                {"builtin:raise_right", L(L"內建測試：舉右手", L"Built-in: Raise Right Arm", L"内蔵テスト：右手を上げる")},
                {"builtin:raise_both", L(L"內建測試：舉雙手", L"Built-in: Raise Both Arms", L"内蔵テスト：両手を上げる")}
            };
            for (const auto& c : snap.clips) {
                if (c.actor != 0) choices.push_back({"clip:" + c.id, Wide(c.name)});
            }
            for (size_t k = 0; k < choices.size(); ++k) {
                AppendMenuW(menu, MF_STRING | (choices[k].first == snap.selectedMotion ? MF_CHECKED : 0), k + 1, choices[k].second.c_str());
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen > 0 && chosen <= choices.size() && executeCmd) {
                executeCmd({Action::SelectMotion, 0, 0.f, choices[chosen - 1].first});
            }
        } else if (act == Action::MasterSelectMotion && idx == -1) {
            HMENU menu = CreatePopupMenu();
            std::vector<std::pair<std::string, std::wstring>> choices{
                {"none", L(L"無", L"None", L"なし")}
            };
            for (const auto& c : snap.clips) {
                if (c.actor == 0) choices.push_back({"clip:" + c.id, Wide(c.name)});
            }
            for (size_t k = 0; k < choices.size(); ++k) {
                AppendMenuW(menu, MF_STRING | (choices[k].first == snap.masterMotion ? MF_CHECKED : 0), k + 1, choices[k].second.c_str());
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen > 0 && chosen <= choices.size() && executeCmd) {
                executeCmd({Action::MasterSelectMotion, 0, 0.f, choices[chosen - 1].first});
            }
        } else if (act == Action::AttachSetTarget && idx == -1) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* targetLabels[5]{
                L(L"關閉 (Off)", L"Off", L"オフ (Off)"),
                L(L"嘴部 (Mouth)", L"Mouth", L"口 (Mouth)"),
                L(L"骨盆 (Pelvis)", L"Pelvis", L"骨盤 (Pelvis)"),
                L(L"左手 (Left Hand)", L"Left Hand", L"左手 (Left Hand)"),
                L(L"右手 (Right Hand)", L"Right Hand", L"右手 (Right Hand)")
            };
            for (int k = 0; k < 5; ++k) {
                AppendMenuW(menu, MF_STRING | (snap.attachTarget == k ? MF_CHECKED : 0), k + 1, targetLabels[k]);
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 5 && executeCmd) {
                executeCmd({Action::AttachSetTarget, int(chosen - 1)});
            }
        } else if (act == Action::SoundSelectVoice && idx == -1) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* voiceLabels[3]{
                L(L"關閉 (Off)", L"Off", L"オフ (Off)"),
                L(L"輕柔 (Light)", L"Light", L"ライト (Light)"),
                L(L"深沉 (Deep)", L"Deep", L"ディープ (Deep)")
            };
            for (int k = 0; k < 3; ++k) {
                AppendMenuW(menu, MF_STRING | (snap.soundVoice == k ? MF_CHECKED : 0), k + 1, voiceLabels[k]);
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 3 && executeCmd) {
                executeCmd({Action::SoundSelectVoice, int(chosen - 1)});
            }
        } else if (act == Action::SlotTrigger && idx == -1) {
            selectedSlot = (selectedSlot + 1) % 9;
        } else if (act == Action::SlotAssign) {
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L(L"（清除插槽）", L"(Clear Slot)", L"（スロットをクリア）"));
            for (size_t k = 0; k < snap.pairs.size(); ++k) {
                AppendMenuW(menu, MF_STRING, k + 2, Wide(snap.pairs[k].name).c_str());
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen == 1 && executeCmd) executeCmd({Action::SlotAssign, idx, 0.f, ""});
            else if (chosen >= 2 && chosen - 2 < snap.pairs.size() && executeCmd) executeCmd({Action::SlotAssign, idx, 0.f, snap.pairs[chosen - 2].id});
        } else if (act == Action::ImportSelectTarget) {
            // ONLY list unique base character names ("母模型"); spawns using bound skin!
            HMENU menu = CreatePopupMenu();
            if (menu) {
                std::vector<std::string> baseKeys;
                std::unordered_map<std::string, bool> seen;
                std::string curSelBase = snap.selectedActorName.empty() ? "" : GflRoster::BaseCharacterKey(snap.selectedActorName);
                for (const auto& r : snap.roster) {
                    if (!r.enabled) continue;
                    std::string bk = GflRoster::BaseCharacterKey(r.id);
                    if (seen.contains(bk)) continue;
                    seen[bk] = true;
                    baseKeys.push_back(bk);
                    std::wstring label = Wide(GflRoster::BaseCharacterLabel(bk));
                    auto bit = snap.skinBindings.find(bk);
                    if (bit != snap.skinBindings.end() && !bit->second.empty()) {
                        label += L" [" + Wide(GflRoster::SkinLabel(bit->second)) + L"]";
                    }
                    if (r.loadedInMemory) label += L" ★";
                    UINT flags = MF_STRING | (bk == curSelBase ? MF_CHECKED : 0);
                    if (baseKeys.size() > 1 && (baseKeys.size() - 1) % 22 == 0) flags |= MF_MENUBARBREAK;
                    AppendMenuW(menu, flags, baseKeys.size(), label.c_str());
                }
                if (baseKeys.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L(L"白名單目前沒有啟用的角色", L"No enabled characters in whitelist", L"ホワイトリストに有効なキャラがいません"));
                POINT pt{16, row.y + row.rowHeight};
                ClientToScreen(wnd, &pt);
                auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                DestroyMenu(menu);
                if (chosen > 0 && chosen <= baseKeys.size() && executeCmd) {
                    executeCmd({Action::ImportSelectTarget, 0, 0.f, baseKeys[chosen - 1]});
                }
            }
        } else if (act == Action::SpawnSelect) {
            // Left dropdown: ONLY show unique base characters ("母模型"); resolves bound skin automatically!
            HMENU menu = CreatePopupMenu();
            if (menu) {
                struct BaseChoice {
                    std::string baseKey;
                    std::string label;
                    bool loaded = false;
                    int skinCount = 0;
                };
                std::vector<BaseChoice> bases;
                std::unordered_map<std::string, size_t> baseIdx;
                for (const auto& r : snap.roster) {
                    if (!r.enabled) continue;
                    std::string bk = GflRoster::BaseCharacterKey(r.id);
                    auto it = baseIdx.find(bk);
                    if (it == baseIdx.end()) {
                        baseIdx[bk] = bases.size();
                        bases.push_back({bk, GflRoster::BaseCharacterLabel(bk), r.loadedInMemory, 1});
                    } else {
                        auto& b = bases[it->second];
                        b.loaded = b.loaded || r.loadedInMemory;
                        ++b.skinCount;
                    }
                }
                std::string curBase = snap.spawnSelected.empty() ? "" : GflRoster::BaseCharacterKey(snap.spawnSelected);
                for (size_t bi = 0; bi < bases.size(); ++bi) {
                    std::wstring lbl = Wide(bases[bi].label);
                    auto bit = snap.skinBindings.find(bases[bi].baseKey);
                    if (bit != snap.skinBindings.end() && !bit->second.empty()) {
                        lbl += L" [" + Wide(GflRoster::SkinLabel(bit->second)) + L"]";
                    } else if (bases[bi].skinCount > 1) {
                        lbl += L" (" + std::to_wstring(bases[bi].skinCount) + L")";
                    }
                    if (bases[bi].loaded) lbl += L" ★";
                    UINT flags = MF_STRING | (bases[bi].baseKey == curBase ? MF_CHECKED : 0);
                    if (bi > 0 && bi % 22 == 0) flags |= MF_MENUBARBREAK;
                    AppendMenuW(menu, flags, bi + 1, lbl.c_str());
                }
                if (bases.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L(L"白名單目前沒有啟用的角色", L"No enabled characters", L"有効なキャラがありません"));
                POINT pt{16, row.y + row.rowHeight};
                ClientToScreen(wnd, &pt);
                auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                DestroyMenu(menu);
                if (chosen > 0 && chosen <= bases.size() && executeCmd) {
                    executeCmd({Action::SpawnSelect, 0, 0.f, bases[chosen - 1].baseKey});
                }
            }
        } else if (act == Action::SpawnSelectSkin) {
            // Right dropdown: show ONLY skins/variants of the currently selected base character & bind on click!
            HMENU menu = CreatePopupMenu();
            if (menu) {
                std::string curBase = snap.spawnSelected.empty() ? "" : GflRoster::BaseCharacterKey(snap.spawnSelected);
                std::vector<std::string> skinIds;
                for (const auto& r : snap.roster) {
                    if (!r.enabled || GflRoster::BaseCharacterKey(r.id) != curBase) continue;
                    skinIds.push_back(r.id);
                    std::wstring lbl = Wide(GflRoster::SkinLabel(r.id)) + (r.loadedInMemory ? L" ★" : L"");
                    AppendMenuW(menu, MF_STRING | (r.id == snap.spawnSelected ? MF_CHECKED : 0), skinIds.size(), lbl.c_str());
                }
                if (skinIds.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L(L"無可選時裝", L"No skins", L"衣装なし"));
                int mid = (8 + row.depth * 12 + panelWidth - 8) / 2;
                POINT pt{mid + 4, row.y + row.rowHeight};
                ClientToScreen(wnd, &pt);
                auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                DestroyMenu(menu);
                if (chosen > 0 && chosen <= skinIds.size() && executeCmd) {
                    executeCmd({Action::SpawnSelectSkin, 0, 0.f, skinIds[chosen - 1]});
                }
            }
        } else if (act == Action::ModularSelectSlot) {
            if (row.index >= 0 && size_t(row.index) < snap.modularSlots.size()) {
                const auto& sl = snap.modularSlots[size_t(row.index)];
                HMENU menu = CreatePopupMenu();
                if (menu) {
                    // Menu ID = variant + 100 (so 100 = hidden, 101 = P1, 102 = P2, 103 = P3...)
                    for (int v : sl.variants) {
                        std::wstring lbl = L"P" + std::to_wstring(v);
                        AppendMenuW(menu, MF_STRING | (sl.activeVariant == v ? MF_CHECKED : 0), UINT_PTR(100 + v), lbl.c_str());
                    }
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    AppendMenuW(menu, MF_STRING | (sl.activeVariant == 0 ? MF_CHECKED : 0), 100, L(L"隱藏此部件", L"Hide Part", L"このパーツを非表示"));
                    POINT pt{12 + row.depth * 12, row.y + row.rowHeight};
                    ClientToScreen(wnd, &pt);
                    auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
                    DestroyMenu(menu);
                    if (chosen >= 100 && executeCmd) {
                        executeCmd({Action::ModularSelectSlot, int(chosen - 100), 0.f, sl.slotKey});
                    }
                }
            }
        } else if (act == Action::FreeCamHotkey) {
            HMENU menu = CreatePopupMenu();
            for (int k = VK_F1; k <= VK_F12; ++k) {
                AppendMenuW(menu, MF_STRING | (snap.freeCamHotkey == k ? MF_CHECKED : 0), k, HotkeyLabel(k).c_str());
            }
            bool firstDigit = true;
            for (int k = '0'; k <= '9'; ++k) {
                if (!GflFreeCamera::ValidHotkey(k)) continue;
                UINT flags = MF_STRING | (firstDigit ? MF_MENUBARBREAK : 0) | (snap.freeCamHotkey == k ? MF_CHECKED : 0);
                firstDigit = false;
                AppendMenuW(menu, flags, k, HotkeyLabel(k).c_str());
            }
            bool firstLetter = true;
            for (int k = 'A'; k <= 'Z'; ++k) {
                if (!GflFreeCamera::ValidHotkey(k)) continue;
                UINT flags = MF_STRING | (firstLetter ? MF_MENUBARBREAK : 0) | (snap.freeCamHotkey == k ? MF_CHECKED : 0);
                firstLetter = false;
                AppendMenuW(menu, flags, k, HotkeyLabel(k).c_str());
            }
            POINT pt{16, row.y + row.rowHeight};
            ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen && executeCmd) executeCmd({Action::FreeCamHotkey, int(chosen)});
        } else if (act == Action::FreeCamToggle) {
            if (!snap.freeCamEnabled) SetExpanded(wnd, false);
            if (executeCmd) executeCmd({act, idx, row.value, row.key});
        } else if (act == Action::ExprClimaxPreset) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* items[4]{
                L(L"無（預設高潮）", L"None (Default Climax)", L"なし（標準絶頂）"),
                L(L"羞憤忍耐", L"Reluctant Endurance", L"羞憤我慢"),
                L(L"嬌羞愉悅", L"Playful Shyness", L"嬌羞悦楽"),
                L(L"迷離沉淪", L"Dazed Ecstasy", L"迷離恍惚")
            };
            for (int k = 0; k < 4; ++k) AppendMenuW(menu, MF_STRING | (snap.exprClimaxPreset == k ? MF_CHECKED : 0), k + 1, items[k]);
            POINT pt{16, row.y + row.rowHeight}; ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 4 && executeCmd) executeCmd({Action::ExprClimaxPreset, int(chosen - 1)});
        } else if (act == Action::ExprPresetStage) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* items[3]{
                L(L"階段 1（前段）", L"Stage 1 (Early)", L"段階 1（序盤）"),
                L(L"階段 2（中段）", L"Stage 2 (Mid)", L"段階 2（中盤）"),
                L(L"階段 3（高潮）", L"Stage 3 (Climax)", L"段階 3（絶頂）")
            };
            for (int k = 0; k < 3; ++k) AppendMenuW(menu, MF_STRING | (snap.exprPresetStage == k + 1 ? MF_CHECKED : 0), k + 1, items[k]);
            POINT pt{16, row.y + row.rowHeight}; ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 3 && executeCmd) executeCmd({Action::ExprPresetStage, int(chosen)});
        } else if (act == Action::ExprGaze) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* items[5]{
                L(L"正常", L"Normal", L"通常"),
                L(L"翻白眼", L"Roll Up", L"白目"),
                L(L"鬥雞眼", L"Cross-Eye", L"寄り目"),
                L(L"阿黑顏（翻白＋鬥雞）", L"Ahegao (Roll + Cross)", L"アヘ顔（白目＋寄り目）"),
                L(L"迷離（微垂眼）", L"Dazed (Half-Lid)", L"うっとり（半目）")
            };
            for (int k = 0; k < 5; ++k) AppendMenuW(menu, MF_STRING | (snap.exprGaze == k ? MF_CHECKED : 0), k + 1, items[k]);
            POINT pt{16, row.y + row.rowHeight}; ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 5 && executeCmd) executeCmd({Action::ExprGaze, int(chosen - 1)});
        } else if (act == Action::ExprTremor || act == Action::ExprBrows || act == Action::ExprMouth ||
                   act == Action::ExprTongue || act == Action::ExprBlush) {
            HMENU menu = CreatePopupMenu();
            int cur = 0;
            const wchar_t* items[3]{};
            if (act == Action::ExprTremor) {
                cur = snap.exprTremor;
                items[0] = L(L"關閉", L"Off", L"オフ");
                items[1] = L(L"自動（高潮時）", L"Auto (Climax)", L"自動（絶頂時）");
                items[2] = L(L"常開", L"Always On", L"常時オン");
            } else if (act == Action::ExprBrows) {
                cur = snap.exprBrows;
                items[0] = L(L"關閉", L"Off", L"オフ");
                items[1] = L(L"自動（隨眼神）", L"Auto (Follow Gaze)", L"自動（視線連動）");
                items[2] = L(L"常開", L"Always On", L"常時オン");
            } else if (act == Action::ExprMouth) {
                cur = snap.exprMouth;
                items[0] = L(L"關閉", L"Off", L"オフ");
                items[1] = L(L"微張呼吸", L"Breathing", L"微開呼吸");
                items[2] = L(L"高潮張嘴", L"Climax Open", L"絶頂開口");
            } else if (act == Action::ExprTongue) {
                cur = snap.exprTongue;
                items[0] = L(L"關閉", L"Off", L"オフ");
                items[1] = L(L"自動（高潮張嘴時）", L"Auto (Climax Mouth)", L"自動（絶頂開口時）");
                items[2] = L(L"常開", L"Always On", L"常時オン");
            } else {
                cur = snap.exprBlush;
                items[0] = L(L"關閉", L"Off", L"オフ");
                items[1] = L(L"微紅", L"Light", L"微紅");
                items[2] = L(L"潮紅", L"Deep", L"潮紅");
            }
            for (int k = 0; k < 3; ++k) AppendMenuW(menu, MF_STRING | (cur == k ? MF_CHECKED : 0), k + 1, items[k]);
            POINT pt{16, row.y + row.rowHeight}; ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 3 && executeCmd) executeCmd({act, int(chosen - 1)});
        } else if (act == Action::ExprStudioSlot) {
            HMENU menu = CreatePopupMenu();
            const wchar_t* slotNames[9]{
                L(L"1-1 羞憤忍耐 · 階段 1", L"1-1 Reluctant · Stage 1", L"1-1 羞憤我慢 · 段階 1"),
                L(L"1-2 羞憤忍耐 · 階段 2", L"1-2 Reluctant · Stage 2", L"1-2 羞憤我慢 · 段階 2"),
                L(L"1-3 羞憤忍耐 · 階段 3", L"1-3 Reluctant · Stage 3", L"1-3 羞憤我慢 · 段階 3"),
                L(L"2-1 嬌羞愉悅 · 階段 1", L"2-1 Playful · Stage 1", L"2-1 嬌羞悦楽 · 段階 1"),
                L(L"2-2 嬌羞愉悅 · 階段 2", L"2-2 Playful · Stage 2", L"2-2 嬌羞悦楽 · 段階 2"),
                L(L"2-3 嬌羞愉悅 · 階段 3", L"2-3 Playful · Stage 3", L"2-3 嬌羞悦楽 · 段階 3"),
                L(L"3-1 迷離沉淪 · 階段 1", L"3-1 Dazed · Stage 1", L"3-1 迷離恍惚 · 段階 1"),
                L(L"3-2 迷離沉淪 · 階段 2", L"3-2 Dazed · Stage 2", L"3-2 迷離恍惚 · 段階 2"),
                L(L"3-3 迷離沉淪 · 階段 3", L"3-3 Dazed · Stage 3", L"3-3 迷離恍惚 · 段階 3")
            };
            for (int k = 0; k < 9; ++k) {
                std::wstring lbl = slotNames[k];
                if (snap.exprStudio.slots[static_cast<size_t>(k)].modified) lbl += L" *";
                AppendMenuW(menu, MF_STRING | (snap.exprStudio.activeSlot == k ? MF_CHECKED : 0), k + 1, lbl.c_str());
            }
            POINT pt{16, row.y + row.rowHeight}; ClientToScreen(wnd, &pt);
            auto chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, wnd, nullptr);
            DestroyMenu(menu);
            if (chosen >= 1 && chosen <= 9 && executeCmd) executeCmd({Action::ExprStudioSlot, int(chosen - 1)});
        } else if (act == Action::ExprStudioExport) {
            wchar_t fileBuf[MAX_PATH] = L"expression_studio.json";
            OPENFILENAMEW ofn{};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = wnd;
            ofn.lpstrFilter = L"JSON Files (*.json)\0*.json\0All Files (*.*)\0*.*\0";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = MAX_PATH;
            ofn.lpstrDefExt = L"json";
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
            modalOpen = true;
            BOOL ok = GetSaveFileNameW(&ofn);
            modalOpen = false;
            if (ok && executeCmd) executeCmd({Action::ExprStudioExport, 0, 0.f, Utf8(fileBuf)});
        } else if (executeCmd) {
            executeCmd({act, idx, row.value, row.key});
        }
        Tick(wnd);
        return 0;
    }
    case WM_CAPTURECHANGED:
        mouseCaptured = false; draggingHeader = false; dragSliderRow = -1; sliderDrag.active = false;
        return 0;
    case WM_MOUSEWHEEL:
        scrollPos -= GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA * 68;
        BuildRows();
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
    case WM_CLOSE:
        if (editing) SetExpanded(wnd, false);
        DestroyWindow(wnd);
        return 0;
    case WM_DESTROY:
        panelWnd = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(wnd, msg, w, l);
}

DWORD WINAPI PanelThread(void*) {
    MSG warm{};
    PeekMessageW(&warm, nullptr, 0, 0, PM_NOREMOVE);
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&PanelThread), &moduleInst);
    WNDCLASSEXW cls{sizeof(cls)};
    cls.hInstance = moduleInst;
    cls.lpfnWndProc = PanelProc;
    cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    cls.lpszClassName = L"GFL2.AnimationImporter.Panel";
    RegisterClassExW(&cls);

    WNDCLASSEXW mcls{sizeof(mcls)};
    mcls.hInstance = moduleInst;
    mcls.lpfnWndProc = AttachmentMarkerProc;
    mcls.lpszClassName = MarkerClass;
    RegisterClassExW(&mcls);

    fontRegular = CreateFontW(-15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    fontTitle = CreateFontW(-18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");
    fontNote = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Microsoft JhengHei UI");

    markerWnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT | WS_EX_LAYERED,
                                MarkerClass, L"", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, moduleInst, nullptr);
    if (markerWnd) SetLayeredWindowAttributes(markerWnd, MarkerKeyColor, 0, LWA_COLORKEY);

    HWND wnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, cls.lpszClassName, L"GFL2 Animation Importer",
                               WS_POPUP, 0, 0, 210, 44, nullptr, nullptr, moduleInst, nullptr);
    panelWnd = wnd;
    if (!wnd) {
        if (markerWnd && IsWindow(markerWnd)) DestroyWindow(markerWnd);
        markerWnd = nullptr;
        UnregisterClassW(MarkerClass, moduleInst);
        return 1;
    }
    SetTimer(wnd, 1, 80, nullptr);
    MSG msg{};
    while (!closing && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (editing) SetExpanded(wnd, false);
    if (markerWnd && IsWindow(markerWnd)) DestroyWindow(markerWnd);
    markerWnd = nullptr;
    if (IsWindow(wnd)) DestroyWindow(wnd);
    DeleteObject(fontRegular); DeleteObject(fontTitle); DeleteObject(fontNote);
    UnregisterClassW(MarkerClass, moduleInst);
    UnregisterClassW(cls.lpszClassName, moduleInst);
    return 0;
}

} // namespace

bool Start(ReadFn read, ExecFn exec) {
    if (threadHandle) return true;
    readSnapshot = read;
    executeCmd = exec;
    closing = false;
    visible = true;
    threadHandle = CreateThread(nullptr, 0, PanelThread, nullptr, 0, &threadId);
    return threadHandle != nullptr;
}

void Stop() {
    closing = true;
    mouseCaptured = false;
    if (threadHandle) {
        HWND w = panelWnd.load();
        if (w) PostMessageW(w, WM_CLOSE, 0, 0);
        PostThreadMessageW(threadId, WM_QUIT, 0, 0);
        WaitForSingleObject(threadHandle, 2000);
        CloseHandle(threadHandle);
        threadHandle = nullptr;
    }
    panelWnd = nullptr;
}

void Show(bool v) { visible = v; }
bool Editing() { return editing.load(); }
bool MouseOver() {
    if (mouseCaptured) return true;
    HWND w = panelWnd.load();
    if (!w || !IsWindowVisible(w)) return false;
    POINT pt{}; RECT rc{};
    return GetCursorPos(&pt) && GetWindowRect(w, &rc) && PtInRect(&rc, pt);
}

} // namespace GflPanel
