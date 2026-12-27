# binswer on Windows

**Experimental Windows 11 x64 build.** The desktop interface uses WinForms and Microsoft Edge WebView2.

## Run the portable build

Extract the ZIP into its own folder and start `binswer.exe` from that folder. The ZIP includes the .NET runtime. If the browser reports that WebView2 is missing, install the [Microsoft Edge WebView2 Evergreen Runtime](https://developer.microsoft.com/en-us/microsoft-edge/webview2/#download-section) and restart binswer.

The build has tabs, DuckDuckGo, an optional domain blocker, English and German, and the same logo as the Linux version. Hidden tabs can be suspended. A tab with detected audio or a camera or microphone grant for its current document is kept active. Reopening a closed tab restores its address.

Binswer uses a temporary WebView2 InPrivate profile. It attempts to remove that profile on normal exit. An interrupted exit or locked files can leave a cache folder in the system's temporary directory. The language preference is stored separately under the user's local application data directory. TLS certificate errors are blocked. The camera and microphone require approval in the current tab. WebView2 and Windows manage the runtime's own browser services and updates.

## Build from source

Use the .NET 10 SDK.

```powershell
dotnet publish windows/Binswer.Windows.csproj -c Release -r win-x64 --self-contained true
```

The Windows executable was cross-built on Linux. Address parsing and blocker rules were tested separately. The graphical app and WebView2 interaction still need a native Windows smoke test. The Linux performance measurements do not apply to this build.

The [MIT license for binswer](../LICENSE) applies to the project's code and branding. Microsoft supplies separate license and notice files for the bundled dependencies.
