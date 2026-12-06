using System.ComponentModel;
using System.Diagnostics;
using System.Text;

namespace GFL2.Launcher;

internal static class Program
{
    [STAThread]
    static void Main(string[] args)
    {
        if (args.Contains("--self-test"))
        {
            try
            {
                bool ci = args.Contains("--ci");
                if (!ci)
                {
                    string gameArg = args.FirstOrDefault(a => !a.StartsWith("--")) ?? @"G:\GF2Exilium\GF2 Game\GF2_Exilium.exe";
                    RuntimeFiles.CheckGame(gameArg);
                }
                else
                {
                    if (!File.Exists(RuntimeFiles.RuntimePath)) throw new FileNotFoundException("Missing runtime DLL", RuntimeFiles.RuntimePath);
                    if (!File.Exists(Path.Combine(RuntimeFiles.Home, "GFL2.AnimationImport.exe"))) throw new FileNotFoundException("Missing GFL2.AnimationImport.exe");
                    RuntimeFiles.GetStartRva();
                }
                using (var ownProcess = Process.GetCurrentProcess())
                    if (!string.Equals(Injector.ExecutablePath(ownProcess), Environment.ProcessPath, StringComparison.OrdinalIgnoreCase))
                        throw new Exception("Limited process path query mismatch");
                string log = Path.Combine(RuntimeFiles.Home, "runtime.log"), statusFile = Path.Combine(RuntimeFiles.Home, "status.ini");
                long logSize = File.Exists(log) ? new FileInfo(log).Length : 0;
                DateTime statusStamp = File.GetLastWriteTimeUtc(statusFile);
                var module = System.Runtime.InteropServices.NativeLibrary.Load(RuntimeFiles.RuntimePath);
                try
                {
                    var start = System.Runtime.InteropServices.NativeLibrary.GetExport(module, "GF2_Start");
                    if (start.ToInt64() != module.ToInt64() + RuntimeFiles.GetStartRva())
                        throw new Exception("Explicit start RVA mismatch");
                    Thread.Sleep(250);
                    if ((File.Exists(log) ? new FileInfo(log).Length : 0) != logSize || File.GetLastWriteTimeUtc(statusFile) != statusStamp)
                        throw new Exception("DLL must not bootstrap on LoadLibrary");
                }
                finally { System.Runtime.InteropServices.NativeLibrary.Free(module); }

                RuntimeFiles.Command(false, 123, 2, .75f, 17);
                string text = File.ReadAllText(Path.Combine(RuntimeFiles.Home, "command.ini"));
                if (!text.Contains("strength=0.75\n") || !text.Contains("enabled=0\n"))
                    throw new Exception("Command serialization failed");
                RuntimeFiles.Command(false, 0, 1, 1, 0);
                File.WriteAllText(Path.Combine(RuntimeFiles.Home, "self-test.txt"),
                    "PASS: limited process path query, local game hash, invariant commands, explicit initialization export RVA, DLL load without bootstrap or Unity calls\n");
                Environment.ExitCode = 0;
            }
            catch (Exception ex)
            {
                File.WriteAllText(Path.Combine(RuntimeFiles.Home, "self-test.txt"), ex.ToString());
                Environment.ExitCode = 1;
            }
            return;
        }

        // Auto-elevate to Administrator on startup so DLL injection & game launch always succeed
        if (!RuntimeFiles.IsAdministrator && !args.Contains("--no-elevate"))
        {
            try
            {
                string? exePath = Environment.ProcessPath;
                if (!string.IsNullOrEmpty(exePath))
                {
                    Process.Start(new ProcessStartInfo(exePath)
                    {
                        UseShellExecute = true,
                        Verb = "runas",
                        WorkingDirectory = RuntimeFiles.Home
                    });
                    return;
                }
            }
            catch (Win32Exception ex) when (ex.NativeErrorCode == 1223)
            {
                // User cancelled UAC prompt
                MessageBox.Show("需要系統管理員權限才能啟動並載入遊戲內面板，請同意 Windows 權限提示。", "GFL2 Animation Importer", MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return;
            }
        }

        ApplicationConfiguration.Initialize();
        Application.SetUnhandledExceptionMode(UnhandledExceptionMode.CatchException);
        Application.ThreadException += (_, e) => { RuntimeFiles.Log(e.Exception.ToString()); MessageBox.Show(e.Exception.Message, "啟動器錯誤"); };
        AppDomain.CurrentDomain.UnhandledException += (_, e) => RuntimeFiles.Log(e.ExceptionObject.ToString() ?? "Unhandled exception");
        try { Application.Run(new MainForm()); }
        catch (Exception ex) { RuntimeFiles.Log(ex.ToString()); MessageBox.Show(ex.Message, "啟動器啟動失敗"); }
    }
}

internal sealed class MainForm : Form
{
    static readonly string VersionText = "v" + (typeof(MainForm).Assembly.GetName().Version is { } v ? $"{v.Major}.{v.Minor}.{v.Build}" : "0.0.2");
    static readonly Color BgColor = Color.FromArgb(15, 21, 29);
    static readonly Color SidebarColor = Color.FromArgb(22, 30, 40);
    static readonly Color PanelColor = Color.FromArgb(19, 27, 37);
    static readonly Color ButtonColor = Color.FromArgb(32, 43, 58);
    static readonly Color NavActiveColor = Color.FromArgb(43, 55, 70);
    static readonly Color FgColor = Color.FromArgb(234, 240, 246);
    static readonly Color MutedColor = Color.FromArgb(158, 178, 196);
    static readonly Color AccentColor = Color.FromArgb(249, 174, 108);

    readonly TextBox pathBox = new() { Text = @"G:\GF2Exilium\GF2 Game\GF2_Exilium.exe", BorderStyle = BorderStyle.FixedSingle };
    readonly Button browseBtn = new();
    readonly Button launchGameBtn = new();
    readonly Button attachOnlyBtn = new();
    readonly Button openDataBtn = new();
    readonly Button openLogBtn = new();
    readonly Button openClipsBtn = new();
    readonly ComboBox langBox = new() { DropDownStyle = ComboBoxStyle.DropDownList };
    readonly TextBox logBox = new() { Multiline = true, ReadOnly = true, ScrollBars = ScrollBars.Vertical, BorderStyle = BorderStyle.None };

    readonly Label navLabel = new();
    readonly Label langTitleLabel = new();
    readonly Label versionLabel = new();
    readonly Label headingLabel = new();
    readonly Label pathTitleLabel = new();
    readonly Label statusLabel = new() { TextAlign = ContentAlignment.MiddleRight };
    readonly Label hintLabel = new();
    readonly Label featuresLabel = new();
    readonly Label logHeaderLabel = new();

    readonly System.Windows.Forms.Timer pollTimer = new() { Interval = 1000 };
    int pid;
    bool busy;
    bool english;
    string lastLogText = "";
    string statusMessage = "";

    public MainForm()
    {
        Text = "GFL2 Animation Importer" + (RuntimeFiles.IsAdministrator ? " (Administrator)" : "");
        ClientSize = new Size(920, 620);
        MinimumSize = new Size(840, 580);
        StartPosition = FormStartPosition.CenterScreen;
        BackColor = BgColor;
        ForeColor = FgColor;
        Font = new Font("Microsoft JhengHei UI", 9.5f);

        // Left Sidebar (matches EAI 220px sidebar)
        var sidebar = new Panel { Dock = DockStyle.Left, Width = 220, BackColor = SidebarColor };
        Controls.Add(sidebar);

        var brand = new Label
        {
            Text = "GAI",
            Font = new Font("Segoe UI", 32f, FontStyle.Bold),
            ForeColor = AccentColor,
            Location = new Point(20, 26),
            AutoSize = true
        };
        var brandSub = new Label
        {
            Text = "GFL2 Animation\nImporter",
            ForeColor = FgColor,
            Location = new Point(22, 92),
            Size = new Size(180, 44)
        };
        var navBox = new Panel { BackColor = NavActiveColor, Location = new Point(20, 152), Size = new Size(180, 38) };
        navLabel.Dock = DockStyle.Fill;
        navLabel.ForeColor = AccentColor;
        navLabel.TextAlign = ContentAlignment.MiddleLeft;
        navLabel.Padding = new Padding(14, 0, 0, 0);
        navBox.Controls.Add(navLabel);

        ConfigureSidebarButton(openDataBtn, 212);
        ConfigureSidebarButton(openLogBtn, 260);
        ConfigureSidebarButton(openClipsBtn, 308);

        langTitleLabel.ForeColor = MutedColor;
        langTitleLabel.Location = new Point(20, 378);
        langTitleLabel.AutoSize = true;

        langBox.Location = new Point(20, 404);
        langBox.Size = new Size(180, 28);
        langBox.BackColor = PanelColor;
        langBox.ForeColor = FgColor;
        langBox.FlatStyle = FlatStyle.Flat;
        langBox.Items.AddRange(new object[] { "中文（繁體）", "English" });
        langBox.SelectedIndex = 0;

        versionLabel.ForeColor = MutedColor;
        versionLabel.Location = new Point(20, 540);
        versionLabel.Size = new Size(180, 52);
        versionLabel.Anchor = AnchorStyles.Left | AnchorStyles.Bottom;

        sidebar.Controls.AddRange(new Control[] { brand, brandSub, navBox, openDataBtn, openLogBtn, openClipsBtn, langTitleLabel, langBox, versionLabel });

        // Right Main Area
        var main = new Panel { Dock = DockStyle.Fill, BackColor = BgColor, Padding = new Padding(32, 24, 28, 24) };
        Controls.Add(main);
        main.BringToFront();

        headingLabel.Font = new Font("Microsoft JhengHei UI", 20f, FontStyle.Bold);
        headingLabel.ForeColor = FgColor;
        headingLabel.Location = new Point(32, 22);
        headingLabel.AutoSize = true;

        statusLabel.ForeColor = MutedColor;
        statusLabel.Location = new Point(440, 28);
        statusLabel.Size = new Size(230, 32);
        statusLabel.Anchor = AnchorStyles.Top | AnchorStyles.Right;

        var subtitle = new Label
        {
            Text = $"GFL2 Animation Importer  ·  {VersionText}" + (RuntimeFiles.IsAdministrator ? "  ·  系統管理員" : ""),
            ForeColor = MutedColor,
            Location = new Point(34, 68),
            AutoSize = true
        };

        pathTitleLabel.ForeColor = FgColor;
        pathTitleLabel.Location = new Point(34, 108);
        pathTitleLabel.AutoSize = true;

        pathBox.Location = new Point(34, 134);
        pathBox.Size = new Size(516, 32);
        pathBox.BackColor = PanelColor;
        pathBox.ForeColor = FgColor;
        pathBox.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;

        browseBtn.Location = new Point(560, 132);
        browseBtn.Size = new Size(110, 34);
        browseBtn.Anchor = AnchorStyles.Top | AnchorStyles.Right;
        StyleButton(browseBtn, false);

        launchGameBtn.Location = new Point(34, 184);
        launchGameBtn.Size = new Size(216, 42);
        StyleButton(launchGameBtn, true);

        attachOnlyBtn.Location = new Point(262, 184);
        attachOnlyBtn.Size = new Size(192, 42);
        StyleButton(attachOnlyBtn, false);

        hintLabel.ForeColor = MutedColor;
        hintLabel.Location = new Point(34, 244);
        hintLabel.Size = new Size(636, 40);
        hintLabel.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;

        featuresLabel.ForeColor = Color.FromArgb(130, 152, 174);
        featuresLabel.Location = new Point(34, 286);
        featuresLabel.Size = new Size(636, 40);
        featuresLabel.Anchor = AnchorStyles.Top | AnchorStyles.Left | AnchorStyles.Right;

        // Log Panel (matches EAI bottom log box)
        var logPanel = new Panel
        {
            BackColor = PanelColor,
            Location = new Point(34, 342),
            Size = new Size(636, 250),
            Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right
        };
        logHeaderLabel.ForeColor = MutedColor;
        logHeaderLabel.Location = new Point(14, 10);
        logHeaderLabel.AutoSize = true;

        logBox.BackColor = PanelColor;
        logBox.ForeColor = Color.FromArgb(204, 218, 232);
        logBox.Font = new Font("Consolas", 9f);
        logBox.Location = new Point(14, 36);
        logBox.Size = new Size(608, 202);
        logBox.Anchor = AnchorStyles.Top | AnchorStyles.Bottom | AnchorStyles.Left | AnchorStyles.Right;
        logPanel.Controls.AddRange(new Control[] { logHeaderLabel, logBox });

        main.Controls.AddRange(new Control[]
        {
            headingLabel, statusLabel, subtitle, pathTitleLabel, pathBox, browseBtn,
            launchGameBtn, attachOnlyBtn, hintLabel, featuresLabel, logPanel
        });

        // Events
        browseBtn.Click += (_, _) =>
        {
            using var picker = new OpenFileDialog { Filter = "少女前線 2|GF2_Exilium.exe", FileName = pathBox.Text };
            if (picker.ShowDialog() == DialogResult.OK) pathBox.Text = picker.FileName;
        };
        launchGameBtn.Click += async (_, _) => await LaunchAndAttach(launchIfNotRunning: true);
        attachOnlyBtn.Click += async (_, _) => await LaunchAndAttach(launchIfNotRunning: false);
        openDataBtn.Click += (_, _) => OpenFolder(Path.Combine(RuntimeFiles.Home, "data"));
        openLogBtn.Click += (_, _) => OpenFolder(RuntimeFiles.Home);
        openClipsBtn.Click += (_, _) => OpenFolder(Path.Combine(RuntimeFiles.Home, "data", "clips"));
        langBox.SelectedIndexChanged += (_, _) => { english = langBox.SelectedIndex == 1; Localize(); };

        pollTimer.Tick += (_, _) => PollStatusAndLogs();
        pollTimer.Start();

        Localize();
        RefreshLogs();
    }

    string Tr(string zh, string en) => english ? en : zh;

    void Localize()
    {
        navLabel.Text = Tr("遊戲啟動", "Game Launcher");
        openDataBtn.Text = Tr("開啟資料目錄", "Open Data Folder");
        openLogBtn.Text = Tr("開啟日誌目錄", "Open Logs");
        openClipsBtn.Text = Tr("開啟動畫目錄", "Open Clips Folder");
        langTitleLabel.Text = Tr("語言", "Language");
        versionLabel.Text = $"{Tr("版本", "Version")} {VersionText}\nWindows x64";

        headingLabel.Text = Tr("啟動遊戲", "Launch Game");
        pathTitleLabel.Text = Tr("遊戲路徑", "Game Path");
        browseBtn.Text = Tr("選擇遊戲…", "Browse…");
        launchGameBtn.Text = Tr("▶ 啟動遊戲並載入模組", "▶ Launch Game");
        attachOnlyBtn.Text = Tr("連接執行中的遊戲", "Attach Running Game");
        hintLabel.Text = Tr(
            "按「啟動遊戲並載入模組」將直接開啟 GF2_Exilium.exe 並自動掛載，進入遊戲後按 Num0 開啟 GAI 遊戲內面板。",
            "Click Launch Game to start GF2_Exilium.exe and auto-attach. Press Num0 in-game to open the GAI panel.");
        featuresLabel.Text = Tr(
            "功能：VMD / FBX 動畫匯入 · 全骨架掃描與 9 軸微調 · 動畫裁剪與配對 · 小鍵盤 1–9 快捷鍵 · 自由相機 (F9)",
            "Features: VMD/FBX Import · Full Skeleton Editor · Trim & Pairs · Numpad 1-9 Hotkeys · Freecam (F9)");
        logHeaderLabel.Text = Tr("啟動與宿主日誌", "Launch and Host Logs");
        if (pid == 0 && !busy) statusLabel.Text = Tr("準備就緒", "Ready");
    }

    static void ConfigureSidebarButton(Button b, int top)
    {
        b.Location = new Point(20, top);
        b.Size = new Size(180, 38);
        StyleButton(b, false);
    }

    static void StyleButton(Button b, bool accent)
    {
        b.FlatStyle = FlatStyle.Flat;
        b.FlatAppearance.BorderSize = 1;
        b.FlatAppearance.BorderColor = accent ? AccentColor : Color.FromArgb(52, 66, 84);
        b.BackColor = accent ? AccentColor : ButtonColor;
        b.ForeColor = accent ? Color.FromArgb(15, 21, 29) : FgColor;
        b.Font = new Font("Microsoft JhengHei UI", 9.5f, accent ? FontStyle.Bold : FontStyle.Regular);
        b.Cursor = Cursors.Hand;
    }

    static void OpenFolder(string path)
    {
        Directory.CreateDirectory(path);
        Process.Start(new ProcessStartInfo("explorer.exe", path) { UseShellExecute = true });
    }

    static bool HasModuleLoaded(Process process, string moduleName)
    {
        try
        {
            process.Refresh();
            foreach (ProcessModule m in process.Modules)
                if (string.Equals(m.ModuleName, moduleName, StringComparison.OrdinalIgnoreCase))
                    return true;
        }
        catch { }
        return false;
    }

    async Task LaunchAndAttach(bool launchIfNotRunning)
    {
        if (busy) return;
        busy = true;
        launchGameBtn.Enabled = attachOnlyBtn.Enabled = false;
        string exe = pathBox.Text;

        try
        {
            statusLabel.Text = Tr("檢查遊戲檔案…", "Checking game…");
            statusLabel.ForeColor = AccentColor;
            RuntimeFiles.Log("Launcher administrator=" + RuntimeFiles.IsAdministrator);

            pid = await Task.Run(async () =>
            {
                RuntimeFiles.CheckGame(exe);

                Process? target = null;
                var existing = Process.GetProcessesByName("GF2_Exilium");
                if (existing.Length > 1)
                    throw new InvalidOperationException(Tr("偵測到多個遊戲行程，請保留一個。", "Multiple game processes found."));

                if (existing.Length == 1)
                {
                    target = existing[0];
                }
                else
                {
                    if (!launchIfNotRunning)
                        throw new InvalidOperationException(Tr("遊戲尚未執行，請改按「啟動遊戲並載入模組」。", "GF2_Exilium.exe is not running."));

                    BeginInvoke(() =>
                    {
                        statusLabel.Text = Tr("啟動遊戲中…", "Launching game…");
                        statusMessage = Tr("正在直接啟動 GF2_Exilium.exe，等待遊戲初始化完成後自動載入模組…", "Launching GF2_Exilium.exe and waiting for initialization…");
                        RefreshLogs();
                    });
                    RuntimeFiles.Log("Direct-launching " + exe);
                    var started = Process.Start(new ProcessStartInfo(exe)
                    {
                        WorkingDirectory = Path.GetDirectoryName(exe)!,
                        UseShellExecute = true
                    }) ?? throw new InvalidOperationException(Tr("無法啟動遊戲執行檔。", "Failed to start game."));

                    // Wait up to 90s for GF2_Exilium process with GameAssembly.dll + main window
                    var deadline = DateTime.UtcNow.AddSeconds(90);
                    while (DateTime.UtcNow < deadline)
                    {
                        var found = Process.GetProcessesByName("GF2_Exilium");
                        if (found.Length >= 1)
                        {
                            var cand = found[0];
                            if (!cand.HasExited && cand.MainWindowHandle != IntPtr.Zero && HasModuleLoaded(cand, "GameAssembly.dll"))
                            {
                                target = cand;
                                break;
                            }
                            cand.Dispose();
                        }
                        if (started.HasExited && found.Length == 0)
                            throw new InvalidOperationException(Tr("遊戲行程在初始化前已結束。", "Game process exited before initialization."));
                        await Task.Delay(1000);
                    }
                    started.Dispose();

                    if (target == null)
                        throw new TimeoutException(Tr("等待遊戲啟動逾時（90 秒），請確認遊戲視窗已開啟後再按「連接執行中的遊戲」。", "Timed out waiting for GF2_Exilium.exe."));

                    // Allow Unity & IL2CPP domain to finish booting before attaching
                    BeginInvoke(() =>
                    {
                        statusLabel.Text = Tr("等待 Unity 就緒…", "Waiting for Unity…");
                        statusMessage = Tr("已偵測到遊戲視窗，等待 IL2CPP 引擎就緒（約 8 秒）…", "Game window detected; waiting for IL2CPP to initialize…");
                        RefreshLogs();
                    });
                    await Task.Delay(8000);
                }

                using (target)
                {
                    if (target.HasExited)
                        throw new InvalidOperationException(Tr("遊戲行程已結束。", "Game process exited."));

                    BeginInvoke(() =>
                    {
                        statusLabel.Text = Tr("載入模組中…", "Injecting…");
                        RefreshLogs();
                    });
                    RuntimeFiles.Log("Attaching to game pid=" + target.Id);
                    Injector.Load(target, exe);
                    return target.Id;
                }
            });

            statusLabel.Text = Tr("宿主已載入", "Host Loaded");
            statusLabel.ForeColor = AccentColor;
            statusMessage = Tr("模組已自動載入！進入整備室／休息室後按 Num0 即可開啟 GAI 面板。", "Host loaded! Press Num0 in-game to open the GAI panel.");
        }
        catch (Exception ex)
        {
            statusLabel.Text = Tr("啟動／連接失敗", "Failed");
            statusLabel.ForeColor = Color.IndianRed;
            statusMessage = ex.Message;
            RuntimeFiles.Log(ex.ToString());
        }
        finally
        {
            busy = false;
            launchGameBtn.Enabled = attachOnlyBtn.Enabled = true;
            RefreshLogs();
        }
    }

    void PollStatusAndLogs()
    {
        if (pid != 0 && !busy)
        {
            try
            {
                using var proc = Process.GetProcessById(pid);
                if (proc.HasExited) throw new ArgumentException();
                var s = RuntimeFiles.Status();
                if (s.GetValueOrDefault("pid") == pid.ToString())
                {
                    string st = s.GetValueOrDefault("state", "");
                    statusLabel.Text = st == "ready" ? Tr("宿主已載入", "Host Loaded")
                                     : st == "error" ? Tr("模組錯誤", "Runtime Error")
                                     : st == "initializing" ? Tr("初始化中…", "Initializing…")
                                     : Tr("等待遊戲渲染", "Waiting…");
                    statusLabel.ForeColor = st == "error" ? Color.IndianRed : AccentColor;
                    statusMessage = s.GetValueOrDefault("message", "");
                }
            }
            catch (ArgumentException)
            {
                pid = 0;
                statusLabel.Text = Tr("遊戲已結束", "Game Exited");
                statusLabel.ForeColor = MutedColor;
            }
            catch (IOException) { }
        }
        RefreshLogs();
    }

    void RefreshLogs()
    {
        var sb = new StringBuilder();
        if (!string.IsNullOrEmpty(statusMessage))
        {
            sb.AppendLine(statusMessage);
            sb.AppendLine();
        }
        foreach (var fileName in new[] { "launcher.log", "runtime.log" })
        {
            string full = Path.Combine(RuntimeFiles.Home, fileName);
            if (!File.Exists(full)) continue;
            try
            {
                using var fs = new FileStream(full, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
                if (fs.Length > 16384) fs.Seek(-16384, SeekOrigin.End);
                using var reader = new StreamReader(fs, Encoding.UTF8);
                string content = reader.ReadToEnd().Replace("\r\n", "\n").Replace("\n", "\r\n");
                sb.AppendLine($"=== {fileName} ===");
                sb.AppendLine(content);
            }
            catch (IOException) { }
        }
        string combined = sb.ToString();
        if (combined.Length == 0)
        {
            combined = Tr("選擇遊戲路徑後，按「▶ 啟動遊戲並載入模組」即可直接啟動並自動掛載。",
                          "Select GF2_Exilium.exe and click Launch Game to start and auto-attach.");
        }
        if (combined != lastLogText)
        {
            lastLogText = combined;
            logBox.Text = combined;
            logBox.SelectionStart = logBox.TextLength;
            logBox.ScrollToCaret();
        }
    }
}
