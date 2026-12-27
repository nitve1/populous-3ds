// The window around build.py: finds the game, fetches what is needed, builds, copies to the SD card.
// Compiled by tool/make.py with the C# compiler every Windows has. The sources of the port are inside the .exe as a zip.
using System; using System.Collections.Generic; using System.Diagnostics; using System.Drawing; using System.IO; using System.IO.Compression; using System.Net;
using System.Reflection; using System.Security.Cryptography; using System.Text; using System.Text.RegularExpressions; using System.Threading; using System.Windows.Forms; using Microsoft.Win32;

class Trouble : Exception { public Trouble(string s) : base(s) { } }

class App : Form
{
    // checked before they are used
    const string PyUrl = "https://api.nuget.org/v3-flatcontainer/python/3.13.7/python.3.13.7.nupkg", PySha512 = "1X7TBUVp/0x51bgfu1zKMthvYHiHt5mYaSkKSxH61fXfdgYb257Idd5rKsh0GAZ/3DOcdDH084hesuGmPJaE2g==";
    const string KitUrl = "https://github.com/devkitPro/installer/releases/download/v3.0.3/devkitProUpdater-3.0.3.exe", KitSha256 = "A4qZ3ITxygtS6eDgdKlKOwZy5te/CYhWPwqwgS3Ls40=";
    const string Page = "https://github.com/nitve1/populous-3ds";

    static bool pl; static string workOpt, gameOpt, outOpt, cardOpt; static bool auto;
    static string T(string en, string p) { return pl ? p : en; }

    string game = "", polish = ""; Process running; bool busy, done, closing; List<string> cards = new List<string>();
    readonly StringBuilder log = new StringBuilder();

    PictureBox pic = new PictureBox(); Label title = L(16, true), g1 = L(10, true), g2 = L(9, false), k1 = L(10, true), k2 = L(9, false), c1 = L(10, true), c2 = L(9, false), status = L(9, false), p2 = L(9, false);
    LinkLabel lang = new LinkLabel(), clean = new LinkLabel(), gog = new LinkLabel(), steam = new LinkLabel(); Button pick = new Button(), pickPl = new Button(), go = new Button(), open = new Button(); ProgressBar bar = new ProgressBar(); TextBox text = new TextBox();
    System.Windows.Forms.Timer look = new System.Windows.Forms.Timer(); float z = 1;

    static Label L(float size, bool bold) { return new Label { AutoSize = false, Font = new Font("Segoe UI", size, bold ? FontStyle.Bold : FontStyle.Regular), UseMnemonic = false }; }

    [STAThread] static int Main(string[] a)
    {
        pl = System.Globalization.CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "pl";
        for (int i = 0; i < a.Length; i++) { string v = i + 1 < a.Length ? a[i + 1] : ""; if (a[i] == "--work") workOpt = v; if (a[i] == "--game") gameOpt = v; if (a[i] == "--out") outOpt = v; if (a[i] == "--card") cardOpt = v; if (a[i] == "--lang") pl = v == "pl"; if (a[i] == "--auto") auto = true; }
        ServicePointManager.SecurityProtocol = (SecurityProtocolType)3072;                           // TLS 1.2
        bool first; using (new Mutex(true, "Populous3DS-build", out first))
        {
            Application.EnableVisualStyles(); Application.SetCompatibleTextRenderingDefault(false);
            if (!first) { MessageBox.Show(T("Populous 3DS is already running.", "Program jest już uruchomiony.")); return 1; }
            var f = new App(); Application.Run(f); return f.done ? 0 : 1;
        }
    }

    // ---- places
    // the compiler for the 3DS does not find folders with letters of another alphabet: then a plain one
    static string Work { get { if (workOpt != null) return Path.GetFullPath(workOpt); string p = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        foreach (char c in p) if (c > 126) { p = Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData); break; } return Path.Combine(p, "Populous3DS"); } }
    static string Out { get { return outOpt ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "Populous 3DS"); } }
    static string Kit()                                                                                // devkitPro, complete
    {
        foreach (string d in new[] { Environment.GetEnvironmentVariable("DEVKITPRO") ?? "", @"C:\devkitPro" })
        {
            if (d == "" || d[0] == '/') continue; bool all = File.Exists(d + @"\devkitARM\bin\arm-none-eabi-gcc.exe");
            foreach (string f in new[] { @"libctru\lib\libctru.a", @"libctru\lib\libcitro3d.a", @"libctru\lib\libcitro2d.a", @"tools\bin\picasso.exe", @"tools\bin\bin2s.exe", @"tools\bin\3dsxtool.exe", @"tools\bin\smdhtool.exe" }) all &= File.Exists(Path.Combine(d, f));
            if (all) return d;
        }
        return null;
    }
    static string Reg(RegistryHive h, string path, string name) { try { using (var b = RegistryKey.OpenBaseKey(h, RegistryView.Registry32)) using (var k = b.OpenSubKey(path)) return k == null ? "" : (k.GetValue(name) as string ?? ""); } catch (Exception) { return ""; } }
    static bool IsGame(string d) { try { return d != "" && File.Exists(Path.Combine(d, "D3DPopTB.exe")); } catch (ArgumentException) { return false; } }
    static string FindGame()
    {
        if (gameOpt != null) return IsGame(gameOpt) ? gameOpt : "";
        var seen = new List<string>(); string st = Reg(RegistryHive.CurrentUser, @"Software\Valve\Steam", "SteamPath").Replace('/', '\\');
        seen.Add(Reg(RegistryHive.LocalMachine, @"SOFTWARE\GOG.com\Games\1207659027", "path"));
        if (st != "") { seen.Add(st + @"\steamapps\common\Populous 3"); try { foreach (Match m in Regex.Matches(File.ReadAllText(st + @"\steamapps\libraryfolders.vdf"), "\"path\"\\s+\"([^\"]+)\"")) seen.Add(m.Groups[1].Value.Replace(@"\\", @"\") + @"\steamapps\common\Populous 3"); } catch (IOException) { } }
        foreach (string s in seen) if (IsGame(s)) return s; return "";
    }
    static List<string> FindCards()                                                                    // only cards that have been in a 3DS: nothing is ever written to another drive
    {
        var r = new List<string>(); if (cardOpt != null) { r.Add(cardOpt); return r; }
        foreach (var d in DriveInfo.GetDrives()) try { if (d.DriveType == DriveType.Removable && d.IsReady && Directory.Exists(d.Name + "Nintendo 3DS")) r.Add(d.Name); } catch (Exception) { }
        return r;
    }

    // ---- the window
    App()
    {
        using (var g = CreateGraphics()) z = g.DpiX / 96f;
        Text = "Populous: The Beginning 3DS"; FormBorderStyle = FormBorderStyle.FixedSingle; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen; BackColor = Color.White; Font = new Font("Segoe UI", 9); ClientSize = new Size(S(560), S(608));
        Put(pic, 0, -60, 560, 180); pic.BackColor = Color.FromArgb(28, 44, 66); pic.SizeMode = PictureBoxSizeMode.Zoom; Put(lang, 488, 126, 60, 20); lang.TextAlign = ContentAlignment.MiddleRight; Put(title, 20, 128, 440, 34);
        Row(g1, g2, 170); Put(pick, 440, 174, 100, 28); Put(gog, 20, 212, 60, 20); Put(steam, 84, 212, 80, 20); Row(k1, k2, 234); Row(c1, c2, 298); Put(p2, 20, 366, 410, 34); Put(pickPl, 440, 364, 100, 28);
        Put(go, 20, 410, 520, 46); go.Font = new Font("Segoe UI", 12, FontStyle.Bold); Put(bar, 20, 466, 520, 16); bar.Maximum = 1000; Put(status, 20, 488, 520, 50); Put(open, 390, 500, 150, 32); open.Visible = false;
        Put(clean, 20, 506, 360, 20); clean.Visible = false; clean.LinkClicked += delegate { Clean(); }; Put(text, 20, 166, 520, 268); text.Multiline = true; text.ReadOnly = true;  text.BackColor = Color.White; text.BorderStyle = BorderStyle.None; text.Font = new Font("Segoe UI", 10); text.TabStop = false; text.Visible = false;
        lang.LinkClicked += delegate { pl = !pl; Words(); }; pick.Click += delegate { Pick(); }; pickPl.Click += delegate { PickPolish(); }; go.Click += delegate { if (done) Again(); else Start(); }; open.Click += delegate { Open(Out); };
        gog.LinkClicked += delegate { Open("https://www.gog.com/en/game/populous_the_beginning"); }; steam.LinkClicked += delegate { Open("https://store.steampowered.com/app/2616430/Populous_The_Beginning/"); };
        look.Interval = 2000; look.Tick += delegate { if (!busy && !done) Refind(); }; look.Start(); game = FindGame(); Cover(); Refind();
        FormClosing += Closing_; Shown += delegate { if (auto) Start(); };
    }
    int S(int v) { return (int)(v * z); }
    void Put(Control c, int x, int y, int w, int h) { c.SetBounds(S(x), S(y + 60), S(w), S(h)); Controls.Add(c); }
    void Row(Label a, Label b, int y) { Put(a, 20, y, 410, 22); Put(b, 20, y + 22, y == 170 ? 410 : 520, y == 170 ? 20 : 38); }
    static void Open(string what) { try { Process.Start(what); } catch (Exception) { } }
    void Cover()                                                                                       // the picture of the game from the player's own disk
    {
        string st = Reg(RegistryHive.CurrentUser, @"Software\Valve\Steam", "SteamPath");
        try { foreach (string f in Directory.GetFiles(st + "/appcache/librarycache/2616430", "library_header.jpg", SearchOption.AllDirectories)) { using (var i = Image.FromFile(f)) pic.Image = Crop(i, .4f); return; } } catch (Exception) { }
        try { using (var zf = ZipFile.OpenRead(Path.Combine(game, "webcache.zip"))) foreach (var e in zf.Entries) if (e.Name.EndsWith("_glx_logo_2x.jpg")) { using (var s = e.Open()) using (var i = Image.FromStream(s)) pic.Image = Crop(i, .4f); return; } } catch (Exception) { }
    }
    Image Crop(Image i, float at)
    {
        var b = new Bitmap(pic.Width, pic.Height); float h = i.Width * (float)b.Height / b.Width; if (h > i.Height) h = i.Height;
        using (var g = Graphics.FromImage(b)) { g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic; g.DrawImage(i, new RectangleF(0, 0, b.Width, b.Height), new RectangleF(0, (i.Height - h) * at, i.Width, h), GraphicsUnit.Pixel); } return b;
    }
    void Refind() { if (!IsGame(game)) { game = FindGame(); if (game != "" && pic.Image == null) Cover(); } cards = FindCards(); Words(); }
    static void Set(Control c, string s) { if (c.Text != s) c.Text = s; }
    void State(Label l, bool ok, string s) { Set(l, (ok ? "✔  " : "•  ") + s); l.ForeColor = ok ? Color.FromArgb(20, 120, 50) : Color.FromArgb(170, 90, 0); }
    void Words()
    {
        bool have = game != "", kit = Kit() != null; Set(lang, pl ? "English" : "Polski"); Set(title, done ? T("Ready to install", "Gotowe do instalacji") : T("Create the 3DS version", "Utwórz wersję na 3DS"));
        State(g1, have, have ? T("Game found", "Znaleziono grę") : T("Game not found", "Nie znaleziono gry")); Set(g2, have ? game : T("Install it from GOG or Steam, or select its folder.", "Zainstaluj ją z GOG-a lub Steama albo wskaż jej folder.")); gog.Visible = steam.Visible = !have && !done && !busy; Set(gog, "GOG"); Set(steam, "Steam");
        State(k1, kit, kit ? T("devkitPro is installed", "devkitPro jest zainstalowane") : T("devkitPro is required (free)", "Wymagane jest devkitPro (bezpłatne)")); Set(k2, kit ? T("Tools for building 3DS software.", "Narzędzia do tworzenia programów na 3DS.") : T("The installer opens after you click Create. Keep the default options.", "Instalator otworzy się po kliknięciu Utwórz. Zostaw domyślne ustawienia."));
        State(c1, cards.Count > 0, cards.Count > 0 ? T("3DS SD card: ", "Karta SD konsoli 3DS: ") + cards[0] : T("No 3DS SD card detected", "Nie wykryto karty SD konsoli 3DS"));
        Set(c2, cards.Count > 0 ? T("The files will be copied to the card and saved on the desktop.", "Pliki zostaną skopiowane na kartę i zapisane na pulpicie.") : T("Insert the card, or continue without it and copy the files from the desktop later.", "Włóż kartę albo kontynuuj bez niej i skopiuj pliki z pulpitu później."));
        Set(p2, polish != "" ? T("Polish language file: ", "Polski plik językowy: ") + polish : T("Polish language file (optional)", "Polska wersja językowa (opcjonalnie)")); Set(pick, T("Browse...", "Przeglądaj...")); Set(pickPl, T("Add...", "Dodaj...")); Set(clean, T("Delete temporary files (750 MB)", "Usuń pliki tymczasowe (750 MB)")); Set(open, T("Open folder", "Otwórz folder"));
        Set(go, done ? T("Close", "Zamknij") : busy ? T("Working...", "Trwa tworzenie...") : T("Create", "Utwórz")); go.Enabled = done || (!busy && have); pick.Enabled = pickPl.Enabled = !busy; if (done) Set(text, After());
    }
    void Pick() { using (var d = new FolderBrowserDialog { Description = T("Select the game folder (it contains D3DPopTB.exe)", "Wskaż folder gry (zawiera plik D3DPopTB.exe)") }) if (d.ShowDialog(this) == DialogResult.OK) { if (IsGame(d.SelectedPath)) { game = d.SelectedPath; Words(); } else MessageBox.Show(this, T("This folder does not contain D3DPopTB.exe.", "W tym folderze nie ma pliku D3DPopTB.exe.")); } }
    void PickPolish() { using (var d = new OpenFileDialog { Filter = "lang07.dat|lang07.dat", Title = T("Select lang07.dat from the \"language\" folder of the Polish edition", "Wskaż plik lang07.dat z folderu \"language\" polskiego wydania") }) if (d.ShowDialog(this) == DialogResult.OK) { polish = d.FileName; Words(); } }
    static readonly string[] Made = { "python", "build3ds", "gen3ds_d", "tmp" };
    static void Old(string w) { foreach (string d in Made) foreach (string o in Directory.GetDirectories(w, "old-" + d + "-*")) Directory.Delete(o, true); }
    void Clean()                                                                                       // only what this program has put there; an update makes them again
    {
        clean.Visible = false; Set(status, T("Deleting temporary files...", "Usuwanie plików tymczasowych...")); string w = Work; new Thread(delegate ()
        {
            try                                                                                        // renamed first, so that nothing half deleted is ever used; goes on when the window is closed
            {
                if (File.Exists(Path.Combine(w, "build.py"))) foreach (string d in Made) if (Directory.Exists(Path.Combine(w, d))) Directory.Move(Path.Combine(w, d), Path.Combine(w, "old-" + d + "-" + DateTime.Now.Ticks));
                Old(w); Say(T("Temporary files deleted.", "Usunięto pliki tymczasowe."), -1);
            }
            catch (Exception e) { Say(e.Message, -1); }
        }).Start();
    }
    void Again() { Close(); }
    void Closing_(object o, FormClosingEventArgs e)
    {
        if (!busy) return;
        if (e.CloseReason == CloseReason.UserClosing && MessageBox.Show(this, T("Cancel and close the program?", "Przerwać i zamknąć program?"), Text, MessageBoxButtons.YesNo) != DialogResult.Yes) { e.Cancel = true; return; }
        closing = true; var p = running; if (p != null) try { Process.Start(new ProcessStartInfo("taskkill", "/T /F /PID " + p.Id) { CreateNoWindow = true, UseShellExecute = false }).WaitForExit(); } catch (Exception) { }
    }

    // ---- the work
    void Ui(Action a) { if (closing) return; try { BeginInvoke(a); } catch (InvalidOperationException) { } }
    void Say(string s, double part) { Ui(delegate { Set(status, s); if (part >= 0) bar.Value = Math.Max(0, Math.Min(1000, (int)(part * 1000))); }); }
    void Start()
    {
        if (busy || game == "") return; busy = true; status.ForeColor = Color.Black; open.Visible = false; bar.Value = 0; log.Length = 0; Words(); string g = game, p = polish, card = cards.Count > 0 ? cards[0] : ""; copied = card;
        new Thread(delegate ()
        {
            string bad = null;
            try { Do(g, p, card); } catch (Trouble e) { bad = e.Message; } catch (Exception e) { bad = e.Message; log.AppendLine(e.ToString()); }
            try { File.WriteAllText(Path.Combine(Work, "log.txt"), log.ToString(), new UTF8Encoding(true)); } catch (Exception) { }
            Ui(delegate { busy = false; if (bad == null) Finish(); else { Failed(bad); } if (auto) { if (bad != null) Console.Error.WriteLine(bad); if (Environment.GetEnvironmentVariable("POP_STAY") == null) Close(); } });
        }) { IsBackground = true }.Start();
    }
    string copied = "";
    void Failed(string s)
    {
        Words(); bar.Value = 0; status.ForeColor = Color.Firebrick; Set(status, T("An error occurred.", "Wystąpił błąd.")); if (auto) return;
        if (s.Length > 900) s = s.Substring(0, 300) + "\n...\n" + s.Substring(s.Length - 600);
        if (MessageBox.Show(this, s + "\n\n" + T("Open the log file? Attach it when reporting the problem.", "Otworzyć plik dziennika? Dołącz go do zgłoszenia problemu."), Text, MessageBoxButtons.YesNo, MessageBoxIcon.Warning) == DialogResult.Yes) Open(Path.Combine(Work, "log.txt"));
    }
    void Finish()
    {
        done = true; bar.Value = 1000; foreach (Control c in new Control[] { g1, g2, k1, k2, c1, c2, p2, pick, pickPl, gog, steam }) c.Visible = false;
        Set(status, copied != "" ? T("Copied to the SD card. You can now remove the card.", "Skopiowano na kartę SD. Można wyjąć kartę.") : ""); bar.Visible = false; go.Top = S(500); status.Top = S(552); status.Height = S(20); clean.Top = S(576); clean.Visible = true; open.Top = S(558); status.Width = S(360); text.Visible = true; open.Visible = true; Words(); text.Select(0, 0); go.Focus();
    }
    string After()
    {
        var s = new List<string>(); int n = 1; bool sound = copied == "" || !File.Exists(Path.Combine(copied, @"3ds\dspfirm.cdc")), luma = copied == "" || File.Exists(Path.Combine(copied, "boot.firm"));
        if (!luma) s.Add(T("Luma3DS was not found on this card. Installing the game requires custom firmware. If your console does not have it, follow 3ds.hacks.guide first.", "Na karcie nie znaleziono Luma3DS. Do instalacji potrzebne jest custom firmware. Jeśli konsola go nie ma, zacznij od poradnika 3ds.hacks.guide."));
        if (copied == "") s.Add(n++ + ". " + T("Turn off the console and insert its SD card into the PC. Copy the 3ds and cias folders from \"Populous 3DS\" on the desktop to the card. If asked, merge the folders.", "Wyłącz konsolę i włóż jej kartę SD do komputera. Skopiuj na kartę foldery 3ds i cias z folderu \"Populous 3DS\" na pulpicie. Jeśli pojawi się pytanie, zezwól na scalenie folderów."));
        s.Add(n++ + ". " + T("Put the SD card back in the console and turn it on.", "Włóż kartę SD do konsoli i włącz ją."));
        s.Add(n++ + ". " + T("Open FBI and go to SD > cias > populous.cia. Select Install CIA and press A to confirm.", "Uruchom FBI i przejdź do SD > cias > populous.cia. Wybierz Install CIA i potwierdź przyciskiem A."));
        if (sound) s.Add(n++ + ". " + T("If homebrew has no sound on your console: press L + Down + SELECT, open Miscellaneous options and select Dump DSP firmware. This is needed only once.", "Jeśli programy homebrew nie mają dźwięku: naciśnij L + Dół + SELECT, otwórz Miscellaneous options i wybierz Dump DSP firmware. Wystarczy zrobić to raz."));
        s.Add(n++ + ". " + T("Return to the HOME menu and start the game.", "Wróć do menu HOME i uruchom grę.")); s.Add(T("These files contain copyrighted game data. Do not share them.", "Pliki zawierają dane gry chronione prawem autorskim. Nie udostępniaj ich."));
        return string.Join("\r\n\r\n", s.ToArray());
    }

    byte[] Get(string url, string what, double from, double to)
    {
        try
        {
            var q = (HttpWebRequest)WebRequest.Create(url); q.UserAgent = "Populous3DS"; q.Timeout = 30000; q.ReadWriteTimeout = 30000;
            using (var a = q.GetResponse()) using (var i = a.GetResponseStream()) using (var o = new MemoryStream())
            {
                var b = new byte[65536]; int n; long all = Math.Max(1, a.ContentLength); while ((n = i.Read(b, 0, b.Length)) > 0) { o.Write(b, 0, n); Say(what + "  " + (o.Length >> 20) + " / " + (all >> 20) + " MB", from + (to - from) * o.Length / all); }
                return o.ToArray();
            }
        }
        catch (Exception e) { log.AppendLine(e.ToString()); throw new Trouble(T("Download failed:\n", "Nie udało się pobrać pliku:\n") + url + "\n" + e.Message + "\n\n" + T("Check your internet connection and try again.", "Sprawdź połączenie z internetem i spróbuj ponownie.")); }
    }
    static void Check(HashAlgorithm h, byte[] d, string want, string url) { if (Convert.ToBase64String(h.ComputeHash(d)) != want) throw new Trouble(url + "\n" + T("The downloaded file failed verification and was not used. Check for an update to this program:\n", "Pobrany plik nie przeszedł weryfikacji i nie został użyty. Sprawdź dostępność nowszej wersji programu:\n") + Page); }
    static void Unzip(Stream s, string to, string only)
    {
        string root = Path.GetFullPath(to) + "\\";
        using (var a = new ZipArchive(s)) foreach (var e in a.Entries)
        {
            if (e.Name == "" || !e.FullName.StartsWith(only)) continue; string f = Path.GetFullPath(Path.Combine(to, Uri.UnescapeDataString(e.FullName.Substring(only.Length)))); if (!f.StartsWith(root)) continue;
            Directory.CreateDirectory(Path.GetDirectoryName(f)); e.ExtractToFile(f, true);
        }
    }
    void Do(string g, string p, string card)
    {
        string w = Work, py = Path.Combine(w, "python"); Directory.CreateDirectory(w); try { Old(w); } catch (Exception e) { log.AppendLine(e.Message); } Directory.CreateDirectory(Path.Combine(w, "tmp"));
        if (new DriveInfo(Path.GetPathRoot(w)).AvailableFreeSpace < 2L << 30) throw new Trouble(T("Not enough disk space. At least 2 GB is required.", "Za mało miejsca na dysku. Wymagane jest co najmniej 2 GB."));
        using (var s = Assembly.GetExecutingAssembly().GetManifestResourceStream("source.zip")) Unzip(s, w, "");
        if (!File.Exists(Path.Combine(py, "ready")))
        {
            var d = Get(PyUrl, T("Downloading Python...", "Pobieranie Pythona..."), 0, .04); Check(SHA512.Create(), d, PySha512, PyUrl); Say(T("Extracting Python...", "Rozpakowywanie Pythona..."), .04);
            Unzip(new MemoryStream(d), py, "tools/"); File.WriteAllText(Path.Combine(py, "ready"), "");
        }
        if (Kit() == null)
        {
            var d = Get(KitUrl, T("Downloading the devkitPro installer...", "Pobieranie instalatora devkitPro..."), .04, .05); Check(SHA256.Create(), d, KitSha256, KitUrl); string f = Path.Combine(w, "devkitProUpdater-3.0.3.exe"); File.WriteAllBytes(f, d);
            Say(T("Complete the devkitPro installation with the default options. The process will then continue automatically.", "Dokończ instalację devkitPro z domyślnymi ustawieniami. Tworzenie gry zostanie potem automatycznie wznowione."), .05);
            try { using (var q = Process.Start(new ProcessStartInfo(f) { UseShellExecute = true, WorkingDirectory = w })) q.WaitForExit(); } catch (System.ComponentModel.Win32Exception) { throw new Trouble(T("The devkitPro installer requires administrator permission. Try again and select Yes when prompted by Windows.", "Instalator devkitPro wymaga uprawnień administratora. Spróbuj ponownie i wybierz Tak w oknie systemu Windows.")); }
            if (Kit() == null) throw new Trouble(T("devkitPro was not fully installed. Try again with the default folder (C:\\devkitPro) and 3DS Development selected.", "devkitPro nie zostało w pełni zainstalowane. Spróbuj ponownie z domyślnym folderem (C:\\devkitPro) i zaznaczoną opcją 3DS Development."));
        }
        var a = new StringBuilder("-u build.py " + Q(g) + " --to " + Q(Out) + " --lang " + (pl ? "pl" : "en")); if (p != "") a.Append(" --polish " + Q(p)); if (card != "") a.Append(" --card " + Q(card));
        var i = new ProcessStartInfo(Path.Combine(py, "python.exe"), a.ToString()) { WorkingDirectory = w, UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true, RedirectStandardError = true, RedirectStandardInput = true, StandardOutputEncoding = Encoding.UTF8, StandardErrorEncoding = Encoding.UTF8 };
        foreach (string v in new[] { "PYTHONHOME", "PYTHONPATH", "PYTHONSTARTUP" }) i.EnvironmentVariables.Remove(v); i.EnvironmentVariables["PYTHONUTF8"] = "1"; i.EnvironmentVariables["PYTHONNOUSERSITE"] = "1"; i.EnvironmentVariables["TMP"] = i.EnvironmentVariables["TEMP"] = Path.Combine(w, "tmp"); i.EnvironmentVariables["DEVKITPRO"] = Kit();
        string last = ""; var err = new StringBuilder(); double from = .05, to = .1; string step = "";
        double[] at = { 0, .06, .12, .35, .68, .74, .85, 1 }; if (card == "") at[6] = 1;
        using (var q = Process.Start(i))
        {
            running = q; q.StandardInput.Close(); q.ErrorDataReceived += delegate (object o, DataReceivedEventArgs e) { if (e.Data != null) lock (log) { log.AppendLine(e.Data); err.AppendLine(e.Data); } }; q.BeginErrorReadLine(); var line = new StringBuilder(); int ch; var all = new StringBuilder();
            while ((ch = q.StandardOutput.Read()) >= 0)
            {
                if (ch != '\r' && ch != '\n') { line.Append((char)ch); continue; } string l = line.ToString(); line.Length = 0; if (l.Trim() == "") continue; last = l.Trim(); if (ch == '\n' || !Regex.IsMatch(l, @"^\s*\d+ / \d+")) { lock (log) log.AppendLine(l); all.AppendLine(l); }
                var m = Regex.Match(l, @"^\[(\d)/7\] (.*)"); if (m.Success) { int n = int.Parse(m.Groups[1].Value); step = m.Groups[2].Value; from = at[n - 1 < 1 ? 1 : n - 1]; to = at[n]; if (n == 1) from = .05; Say(step + "...", from); continue; }
                m = Regex.Match(l, @"^\s*(\d+) / (\d+)(.*)"); if (m.Success) { double x = double.Parse(m.Groups[1].Value), y = Math.Max(1, double.Parse(m.Groups[2].Value)); Say(step + "...  " + l.Trim(), from + (to - from) * x / y); } else if (l.StartsWith("  ") && l.Contains("http") || l.Contains("==")) Say(step + "...\n" + (last.Length > 90 ? last.Substring(0, 90) + "..." : last), -1);
            }
            q.WaitForExit(); running = null;
            if (q.ExitCode != 0) { string t = all.ToString(); int k = t.LastIndexOf("  !!  "); throw new Trouble(k >= 0 ? Regex.Replace(t.Substring(k + 6), @"(?m)^ {6}", "").Trim() : (err.Length > 0 ? err.ToString() : last)); }
        }
    }
    static string Q(string s) { if (s.EndsWith("\\")) s += "\\"; return "\"" + s + "\""; }
}
