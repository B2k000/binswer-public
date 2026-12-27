// SPDX-License-Identifier: MIT

using System.Reflection;
using System.Runtime.InteropServices;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

namespace Binswer;

internal sealed class BrowserWindow : Form
{
    private static readonly Color Surface = Color.FromArgb(34, 34, 38);
    private static readonly Color PanelColor = Color.FromArgb(42, 42, 47);
    private static readonly Color SelectedColor = Color.FromArgb(58, 55, 66);
    private static readonly Color TextColor = Color.FromArgb(235, 231, 240);
    private static readonly TimeSpan IdleAfter = TimeSpan.FromMinutes(3);
    private static readonly string Preferences = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "binswer", "windows-language");

    private readonly string _profile;
    private readonly List<Tab> _tabs = [];
    private readonly List<Uri?> _closed = [];
    private readonly FlowLayoutPanel _strip = new()
    {
        Dock = DockStyle.Fill, WrapContents = false, AutoScroll = true, BackColor = PanelColor
    };
    private readonly Panel _pages = new() { Dock = DockStyle.Fill, BackColor = Surface };
    private readonly Panel _home;
    private readonly TextBox _search = Field();
    private readonly TextBox _address = Field();
    private readonly Button _new = Button("+");
    private readonly Button _back = Button("‹");
    private readonly Button _forward = Button("›");
    private readonly Button _reload = Button("↻");
    private readonly Button _block = Button("");
    private readonly ComboBox _language = new() { DropDownStyle = ComboBoxStyle.DropDownList, Dock = DockStyle.Fill };
    private readonly Label _status = new()
    {
        Dock = DockStyle.Fill, AutoSize = true, Padding = new(8, 3, 8, 3), ForeColor = TextColor, BackColor = PanelColor
    };
    private readonly System.Windows.Forms.Timer _idleTimer = new() { Interval = 10_000 };
    private Task<CoreWebView2Environment>? _engine;
    private Tab? _active;
    private bool _german = ReadLanguage();
    private bool _blocker = true;
    private bool _closing;

    internal BrowserWindow(string profile)
    {
        _profile = profile;
        Text = "binswer";
        ClientSize = new(1100, 730);
        MinimumSize = new(570, 360);
        BackColor = Surface;
        ForeColor = TextColor;
        Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);

        var layout = new TableLayoutPanel
        {
            Dock = DockStyle.Fill, ColumnCount = 1, RowCount = 4, Margin = Padding.Empty
        };
        layout.ColumnStyles.Add(new(SizeType.Percent, 100));
        layout.RowStyles.Add(new(SizeType.Absolute, 40));
        layout.RowStyles.Add(new(SizeType.Absolute, 38));
        layout.RowStyles.Add(new(SizeType.AutoSize));
        layout.RowStyles.Add(new(SizeType.Percent, 100));
        var tabs = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 2, BackColor = PanelColor };
        tabs.ColumnStyles.Add(new(SizeType.Percent, 100));
        tabs.ColumnStyles.Add(new(SizeType.Absolute, 43));
        tabs.Controls.Add(_strip, 0, 0);
        tabs.Controls.Add(_new, 1, 0);

        var toolbar = new TableLayoutPanel
        {
            Dock = DockStyle.Fill, ColumnCount = 6, BackColor = PanelColor, Padding = new(5, 2, 5, 2)
        };
        for (var i = 0; i < 3; i++)
            toolbar.ColumnStyles.Add(new(SizeType.Absolute, 34));
        toolbar.ColumnStyles.Add(new(SizeType.Percent, 100));
        toolbar.ColumnStyles.Add(new(SizeType.Absolute, 103));
        toolbar.ColumnStyles.Add(new(SizeType.Absolute, 86));
        toolbar.Controls.Add(_back, 0, 0);
        toolbar.Controls.Add(_forward, 1, 0);
        toolbar.Controls.Add(_reload, 2, 0);
        toolbar.Controls.Add(_address, 3, 0);
        toolbar.Controls.Add(_block, 4, 0);
        toolbar.Controls.Add(_language, 5, 0);

        _home = CreateHome();
        _pages.Controls.Add(_home);
        layout.Controls.Add(tabs, 0, 0);
        layout.Controls.Add(toolbar, 0, 1);
        layout.Controls.Add(_status, 0, 2);
        layout.Controls.Add(_pages, 0, 3);
        Controls.Add(layout);

        _new.Click += (_, _) => AddTab();
        _back.Click += (_, _) => GoBack();
        _forward.Click += (_, _) => GoForward();
        _reload.Click += (_, _) => Reload();
        _block.Click += (_, _) =>
        {
            _blocker = !_blocker;
            LocalizeChrome();
            if (_active?.View?.CoreWebView2 is { } view)
                view.Reload();
        };
        _language.Items.AddRange(["English", "Deutsch"]);
        _language.SelectedIndex = _german ? 1 : 0;
        _language.SelectedIndexChanged += (_, _) =>
        {
            _german = _language.SelectedIndex == 1;
            SaveLanguage();
            LocalizeChrome();
            foreach (var tab in _tabs)
                UpdateTabTitle(tab);
        };
        _address.KeyDown += Submit;
        _search.KeyDown += Submit;
        _idleTimer.Tick += async (_, _) => await SuspendInactiveAsync();
        _idleTimer.Start();
        LocalizeChrome();
        AddTab();
    }

    private Panel CreateHome()
    {
        var home = new Panel { Dock = DockStyle.Fill, BackColor = Surface };
        var grid = new TableLayoutPanel { Dock = DockStyle.Fill, ColumnCount = 3, RowCount = 4 };
        grid.ColumnStyles.Add(new(SizeType.Percent, 50));
        grid.ColumnStyles.Add(new(SizeType.Absolute, 325));
        grid.ColumnStyles.Add(new(SizeType.Percent, 50));
        grid.RowStyles.Add(new(SizeType.Percent, 46));
        grid.RowStyles.Add(new(SizeType.Absolute, 125));
        grid.RowStyles.Add(new(SizeType.Absolute, 32));
        grid.RowStyles.Add(new(SizeType.Percent, 54));
        using var resource = Assembly.GetExecutingAssembly().GetManifestResourceStream("Binswer.Wordmark");
        using var source = Image.FromStream(resource ?? throw new InvalidOperationException("Logo missing."));
        var picture = new PictureBox
        {
            Dock = DockStyle.Fill, Image = new Bitmap(source), SizeMode = PictureBoxSizeMode.Zoom,
            AccessibleName = "B2k"
        };
        picture.Disposed += (_, _) => picture.Image?.Dispose();
        grid.Controls.Add(picture, 1, 1);
        grid.Controls.Add(_search, 1, 2);
        home.Controls.Add(grid);
        return home;
    }

    private void AddTab(Uri? uri = null)
    {
        var name = Button("");
        name.AutoEllipsis = true;
        name.TextAlign = ContentAlignment.MiddleLeft;
        var close = Button("×");
        var header = new Panel { Width = 152, Height = 30, Margin = new(3, 2, 0, 1), BackColor = PanelColor };
        name.Dock = DockStyle.Fill;
        close.Dock = DockStyle.Right;
        close.Width = 26;
        header.Controls.Add(name);
        header.Controls.Add(close);
        var tab = new Tab(header, name, close);
        name.Click += (_, _) => SelectTab(tab);
        close.Click += (_, _) => CloseTab(tab);
        WireTabDrag(tab);
        _tabs.Add(tab);
        _strip.Controls.Add(header);
        UpdateTabTitle(tab);
        SelectTab(tab);
        if (uri is not null)
            _ = NavigateAsync(tab, uri);
    }

    private void WireTabDrag(Tab tab)
    {
        const string format = "binswer.tab-position";
        Point start = default;
        tab.NameButton.MouseDown += (_, e) => start = e.Location;
        tab.NameButton.MouseMove += (_, e) =>
        {
            if (e.Button != MouseButtons.Left ||
                Math.Abs(e.X - start.X) + Math.Abs(e.Y - start.Y) < SystemInformation.DragSize.Width)
                return;
            var data = new DataObject();
            data.SetData(format, _tabs.IndexOf(tab).ToString(System.Globalization.CultureInfo.InvariantCulture));
            tab.NameButton.DoDragDrop(data, DragDropEffects.Move);
        };
        foreach (var target in new Control[] { tab.Header, tab.NameButton, tab.CloseButton })
        {
            target.AllowDrop = true;
            target.DragEnter += (_, e) =>
                e.Effect = e.Data?.GetDataPresent(format) == true ? DragDropEffects.Move : DragDropEffects.None;
            target.DragDrop += (_, e) =>
            {
                if (e.Data?.GetData(format) is not string value || !int.TryParse(value, out var from) ||
                    from < 0 || from >= _tabs.Count || _tabs[from] == tab)
                    return;
                var moving = _tabs[from];
                var to = _tabs.IndexOf(tab);
                _tabs.RemoveAt(from);
                _tabs.Insert(to, moving);
                _strip.Controls.SetChildIndex(moving.Header, to);
            };
        }
    }

    private void CloseTab(Tab tab)
    {
        int position = _tabs.IndexOf(tab);
        if (position < 0)
            return;
        _closed.Add(tab.Pending ?? tab.Address);
        if (_closed.Count > 12)
            _closed.RemoveAt(0);
        _tabs.RemoveAt(position);
        tab.Header.Dispose();
        tab.View?.Dispose();
        if (_active != tab)
            return;
        _active = null;
        if (_tabs.Count == 0)
            AddTab();
        else
            SelectTab(_tabs[Math.Min(position, _tabs.Count - 1)]);
    }

    private void SelectTab(Tab tab)
    {
        if (_active is { } previous && previous != tab)
        {
            previous.LastUsed = DateTime.UtcNow;
            if (previous.View is { IsDisposed: false } old)
                old.Visible = false;
            previous.Header.BackColor = PanelColor;
            previous.NameButton.BackColor = PanelColor;
            previous.CloseButton.BackColor = PanelColor;
        }
        _active = tab;
        tab.LastUsed = DateTime.UtcNow;
        tab.Header.BackColor = SelectedColor;
        tab.NameButton.BackColor = SelectedColor;
        tab.CloseButton.BackColor = SelectedColor;
        _strip.ScrollControlIntoView(tab.Header);
        if (tab.View is { IsDisposed: false } view)
        {
            if (view.CoreWebView2 is { IsSuspended: true } core)
                core.Resume();
            _home.Visible = false;
            view.Visible = true;
            view.BringToFront();
        }
        else
        {
            _search.Clear();
            _home.Visible = true;
            _home.BringToFront();
        }
        _address.Text = (tab.Pending ?? tab.Address)?.AbsoluteUri ?? "";
        RefreshNavigation();
        if (tab.View is { IsDisposed: false } visible)
            visible.Focus();
        else
            _search.Focus();
    }

    private void Submit(object? sender, KeyEventArgs e)
    {
        if (e.KeyCode != Keys.Enter || _active is not { } tab || sender is not TextBox field)
            return;
        e.SuppressKeyPress = true;
        var uri = BrowserRules.FromInput(field.Text);
        if (uri is not null)
            _ = NavigateAsync(tab, uri);
        else if (!string.IsNullOrWhiteSpace(field.Text))
            SetStatus(tab, Local("Enter an HTTP or HTTPS address.", "Gib eine HTTP- oder HTTPS-Adresse ein."));
    }

    private async Task NavigateAsync(Tab tab, Uri uri)
    {
        tab.Pending = uri;
        try
        {
            await (tab.Initialization ??= InitializeAsync(tab));
            if (!_closing && _tabs.Contains(tab) && tab.Pending is { } next && tab.View?.CoreWebView2 is { } core)
            {
                tab.Pending = null;
                if (core.IsSuspended)
                    core.Resume();
                core.Navigate(next.AbsoluteUri);
                if (tab == _active)
                    tab.View.Focus();
            }
        }
        catch (Exception error) when (error is WebView2RuntimeNotFoundException or COMException
                                    or InvalidOperationException or UnauthorizedAccessException or IOException)
        {
            if (_closing || !_tabs.Contains(tab))
                return;
            tab.Initialization = null;
            tab.Pending = null;
            tab.View?.Dispose();
            tab.View = null;
            if (_engine?.IsFaulted == true)
                _engine = null;
            if (tab == _active)
                SelectTab(tab);
            SetStatus(tab, error is WebView2RuntimeNotFoundException
                ? Local("Install the Microsoft Edge WebView2 Runtime and restart binswer.",
                        "Installiere die Microsoft Edge WebView2 Runtime und starte binswer neu.")
                : Local("The browser engine could not open this page.",
                        "Die Browser-Engine konnte diese Seite nicht öffnen."));
        }
    }

    private async Task InitializeAsync(Tab tab)
    {
        var environment = await (_engine ??= CoreWebView2Environment.CreateAsync(userDataFolder: _profile));
        if (_closing || !_tabs.Contains(tab))
            return;
        var view = new WebView2
        {
            Dock = DockStyle.Fill, Visible = tab == _active, DefaultBackgroundColor = Surface
        };
        tab.View = view;
        _pages.Controls.Add(view);
        if (tab == _active)
            SelectTab(tab);

        var options = environment.CreateCoreWebView2ControllerOptions();
        options.IsInPrivateModeEnabled = true;
        await view.EnsureCoreWebView2Async(environment, options);
        if (_closing || view.IsDisposed || !_tabs.Contains(tab))
            return;
        var core = view.CoreWebView2;
        core.Settings.AreBrowserAcceleratorKeysEnabled = false;
        core.Settings.IsWebMessageEnabled = false;
        core.Settings.AreHostObjectsAllowed = false;

        view.KeyDown += (_, e) =>
        {
            if (!IsShortcut(e.KeyData))
                return;
            var shortcut = e.KeyData;
            e.SuppressKeyPress = true;
            BeginInvoke(() => HandleShortcut(shortcut));
        };
        core.NavigationStarting += (_, e) =>
        {
            if (!Uri.TryCreate(e.Uri, UriKind.Absolute, out var requested) || !BrowserRules.IsWebUri(requested))
            {
                e.Cancel = true;
                return;
            }
            tab.Address = requested;
            tab.InvalidCertificate = false;
            SetStatus(tab, null);
            if (tab == _active)
                _address.Text = requested.AbsoluteUri;
        };
        core.SourceChanged += (_, _) =>
        {
            if (!Uri.TryCreate(core.Source, UriKind.Absolute, out var address) || !BrowserRules.IsWebUri(address))
                return;
            tab.Address = address;
            if (tab == _active && !_address.Focused)
                _address.Text = address.AbsoluteUri;
        };
        core.ContentLoading += (_, _) =>
        {
            tab.DocumentVersion++;
            tab.HasMediaPermission = false;
        };
        core.NavigationCompleted += (_, e) =>
        {
            if (!e.IsSuccess && !tab.InvalidCertificate &&
                e.WebErrorStatus != CoreWebView2WebErrorStatus.OperationCanceled)
                SetStatus(tab, Local("Could not load the page.", "Seite konnte nicht geladen werden."));
            if (tab == _active)
                RefreshNavigation();
        };
        core.DocumentTitleChanged += (_, _) =>
        {
            tab.Title = core.DocumentTitle;
            UpdateTabTitle(tab);
        };
        core.HistoryChanged += (_, _) =>
        {
            if (tab == _active)
                RefreshNavigation();
        };
        core.NewWindowRequested += (_, e) =>
        {
            e.Handled = true;
            if (e.IsUserInitiated && Uri.TryCreate(e.Uri, UriKind.Absolute, out var address) &&
                BrowserRules.IsWebUri(address))
                BeginInvoke(() => AddTab(address));
        };
        core.ServerCertificateErrorDetected += (_, e) =>
        {
            e.Action = CoreWebView2ServerCertificateErrorAction.Cancel;
            tab.InvalidCertificate = true;
            SetStatus(tab, Local("The website's certificate is invalid.", "Das Zertifikat der Website ist ungültig."));
        };
        core.PermissionRequested += (_, e) =>
        {
            e.SavesInProfile = false;
            if (_active != tab ||
                e.PermissionKind is not (CoreWebView2PermissionKind.Camera or CoreWebView2PermissionKind.Microphone) ||
                !Uri.TryCreate(e.Uri, UriKind.Absolute, out var origin) || !BrowserRules.IsWebUri(origin))
            {
                e.State = CoreWebView2PermissionState.Deny;
                return;
            }
            var documentVersion = tab.DocumentVersion;
            var deferral = e.GetDeferral();
            BeginInvoke(() =>
            {
                using (deferral)
                {
                    if (_closing || view.IsDisposed)
                        return;
                    e.State = CoreWebView2PermissionState.Deny;
                    if (_active != tab || tab.DocumentVersion != documentVersion)
                        return;
                    var device = e.PermissionKind == CoreWebView2PermissionKind.Camera
                        ? Local("camera", "Kamera") : Local("microphone", "Mikrofon");
                    var allow = MessageBox.Show(this,
                        Local($"Allow {origin.IdnHost} to use the {device}?", $"{origin.IdnHost} den Zugriff auf {device} erlauben?"),
                        "binswer", MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2)
                        == DialogResult.Yes;
                    if (allow && _active == tab && tab.DocumentVersion == documentVersion)
                    {
                        e.State = CoreWebView2PermissionState.Allow;
                        tab.HasMediaPermission = true;
                    }
                }
            });
        };
        core.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All,
            CoreWebView2WebResourceRequestSourceKinds.Document);
        core.WebResourceRequested += (_, e) =>
        {
            if (_blocker && tab.Address is { } document && e.ResourceContext != CoreWebView2WebResourceContext.Document &&
                Uri.TryCreate(e.Request.Uri, UriKind.Absolute, out var address) && BrowserRules.Blocks(address, document))
                e.Response = environment.CreateWebResourceResponse(null, 403, "Blocked", "");
        };
    }

    private async Task SuspendInactiveAsync()
    {
        _idleTimer.Stop();
        try
        {
            foreach (var tab in _tabs.ToArray())
            {
                if (_closing || tab == _active || tab.HasMediaPermission || DateTime.UtcNow - tab.LastUsed < IdleAfter ||
                    tab.View is not { IsDisposed: false } view || view.CoreWebView2 is not { } core ||
                    core.IsSuspended || core.IsDocumentPlayingAudio)
                    continue;
                try
                {
                    bool suspended = await core.TrySuspendAsync();
                    if (suspended && !_closing && !view.IsDisposed && tab == _active)
                        core.Resume();
                }
                catch (Exception error) when (error is InvalidOperationException or COMException)
                {
                    // Switching tabs or shutting down can make a controller unavailable mid-suspend.
                }
            }
        }
        finally
        {
            if (!_closing)
                _idleTimer.Start();
        }
    }

    private static bool IsShortcut(Keys keys) => keys is
        (Keys.Control | Keys.T) or (Keys.Control | Keys.W) or (Keys.Control | Keys.L) or
        (Keys.Control | Keys.R) or (Keys.Control | Keys.Tab) or (Keys.Control | Keys.Shift | Keys.Tab) or
        (Keys.Control | Keys.Shift | Keys.T) or (Keys.Alt | Keys.Left) or (Keys.Alt | Keys.Right) or Keys.F5;

    protected override bool ProcessCmdKey(ref Message message, Keys keys)
    {
        if (!IsShortcut(keys))
            return base.ProcessCmdKey(ref message, keys);
        HandleShortcut(keys);
        return true;
    }

    private void HandleShortcut(Keys keys)
    {
        if (_closing || _active is not { } tab)
            return;
        switch (keys)
        {
            case Keys.Control | Keys.T:
                AddTab();
                break;
            case Keys.Control | Keys.W:
                CloseTab(tab);
                break;
            case Keys.Control | Keys.L:
                _address.Focus();
                _address.SelectAll();
                break;
            case Keys.Control | Keys.Tab:
            case Keys.Control | Keys.Shift | Keys.Tab:
                int step = keys.HasFlag(Keys.Shift) ? -1 : 1;
                SelectTab(_tabs[(_tabs.IndexOf(tab) + step + _tabs.Count) % _tabs.Count]);
                break;
            case Keys.Control | Keys.Shift | Keys.T:
                if (_closed.Count > 0)
                {
                    var uri = _closed[^1];
                    _closed.RemoveAt(_closed.Count - 1);
                    AddTab(uri);
                }
                break;
            case Keys.Alt | Keys.Left:
                GoBack();
                break;
            case Keys.Alt | Keys.Right:
                GoForward();
                break;
            default:
                Reload();
                break;
        }
    }

    private void GoBack()
    {
        if (_active?.View?.CoreWebView2 is { CanGoBack: true } view)
            view.GoBack();
    }

    private void GoForward()
    {
        if (_active?.View?.CoreWebView2 is { CanGoForward: true } view)
            view.GoForward();
    }

    private void Reload()
    {
        if (_active?.View?.CoreWebView2 is { } view)
            view.Reload();
    }

    private void LocalizeChrome()
    {
        _search.PlaceholderText = Local("Search with DuckDuckGo", "Mit DuckDuckGo suchen");
        _address.PlaceholderText = Local("Address or search", "Adresse oder Suche");
        _search.AccessibleName = _search.PlaceholderText;
        _address.AccessibleName = _address.PlaceholderText;
        _language.AccessibleName = Local("Language", "Sprache");
        _new.AccessibleName = Local("New tab", "Neuer Tab");
        _back.AccessibleName = Local("Back", "Zurück");
        _forward.AccessibleName = Local("Forward", "Vorwärts");
        _reload.AccessibleName = Local("Reload", "Neu laden");
        _block.Text = _blocker ? Local("Blocker on", "Blocker an") : Local("Blocker off", "Blocker aus");
    }

    private void UpdateTabTitle(Tab tab)
    {
        tab.NameButton.Text = string.IsNullOrWhiteSpace(tab.Title)
            ? tab.Address?.Host ?? Local("New tab", "Neuer Tab") : tab.Title;
        tab.CloseButton.AccessibleName = Local("Close tab", "Tab schließen");
        if (tab == _active)
            Text = tab.NameButton.Text + " — binswer";
    }

    private void RefreshNavigation()
    {
        var core = _active?.View?.CoreWebView2;
        _back.Enabled = core?.CanGoBack == true;
        _forward.Enabled = core?.CanGoForward == true;
        _reload.Enabled = core is not null;
        _status.Text = _active?.Status ?? "";
        _status.Visible = _status.Text.Length != 0;
        if (_active is { } tab)
            UpdateTabTitle(tab);
    }

    private void SetStatus(Tab tab, string? status)
    {
        tab.Status = status;
        if (tab == _active)
            RefreshNavigation();
    }

    private string Local(string english, string german) => _german ? german : english;

    private static bool ReadLanguage()
    {
        try { return File.Exists(Preferences) && File.ReadAllText(Preferences).Trim() == "de"; }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException) { return false; }
    }

    private void SaveLanguage()
    {
        var temporary = Preferences + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            Directory.CreateDirectory(Path.GetDirectoryName(Preferences)!);
            File.WriteAllText(temporary, _german ? "de" : "en");
            File.Move(temporary, Preferences, overwrite: true);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            if (_active is { } tab)
                SetStatus(tab, Local("The language preference could not be saved.",
                                     "Die Spracheinstellung konnte nicht gespeichert werden."));
            try { File.Delete(temporary); }
            catch (Exception cleanup) when (cleanup is IOException or UnauthorizedAccessException) { }
        }
    }

    protected override void OnFormClosed(FormClosedEventArgs e)
    {
        _closing = true;
        _idleTimer.Dispose();
        foreach (var tab in _tabs)
            tab.View?.Dispose();
        base.OnFormClosed(e);
    }

    private static TextBox Field() => new()
    {
        Dock = DockStyle.Fill, BackColor = Surface, ForeColor = TextColor, BorderStyle = BorderStyle.FixedSingle
    };

    private static Button Button(string label)
    {
        var button = new Button
        {
            Text = label, Dock = DockStyle.Fill, FlatStyle = FlatStyle.Flat, BackColor = PanelColor,
            ForeColor = TextColor, Margin = new(1)
        };
        button.FlatAppearance.BorderColor = Color.FromArgb(69, 66, 77);
        return button;
    }

    private sealed class Tab(Panel header, Button name, Button close)
    {
        internal Panel Header { get; } = header;
        internal Button NameButton { get; } = name;
        internal Button CloseButton { get; } = close;
        internal WebView2? View { get; set; }
        internal Task? Initialization { get; set; }
        internal Uri? Address { get; set; }
        internal Uri? Pending { get; set; }
        internal string? Title { get; set; }
        internal string? Status { get; set; }
        internal int DocumentVersion { get; set; }
        internal bool HasMediaPermission { get; set; }
        internal bool InvalidCertificate { get; set; }
        internal DateTime LastUsed { get; set; } = DateTime.UtcNow;
    }
}
