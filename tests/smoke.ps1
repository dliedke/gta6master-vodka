param(
    [Parameter(Mandatory)][string]$Loader,
    [Parameter(Mandatory)][string]$TestHost
)
$ErrorActionPreference = 'Stop'

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class Gta6masterSmoke {
    private delegate bool EnumWindowsCallback(IntPtr hwnd, IntPtr parameter);
    [StructLayout(LayoutKind.Sequential)]
    public struct WindowRect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindow(string cls, string title);
    [DllImport("user32.dll")] private static extern bool EnumWindows(EnumWindowsCallback callback, IntPtr parameter);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr hwnd, out uint pid);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr hwnd);
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr hwnd,uint message,IntPtr wparam,IntPtr lparam);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr hwnd,out WindowRect rect);
    [DllImport("user32.dll")] private static extern IntPtr SendMessage(IntPtr hwnd,uint message,IntPtr wparam,IntPtr lparam);
    public static IntPtr FindMenu(uint wantedPid) {
        IntPtr result = IntPtr.Zero;
        EnumWindowsCallback callback = delegate(IntPtr hwnd, IntPtr parameter) {
            var cls = new System.Text.StringBuilder(256);
            GetClassName(hwnd, cls, cls.Capacity);
            if (cls.ToString() != "gta6master.Menu") return true;
            uint owner;
            GetWindowThreadProcessId(hwnd, out owner);
            if (owner == wantedPid) { result = hwnd; return false; }
            return true;
        };
        EnumWindows(callback, IntPtr.Zero);
        GC.KeepAlive(callback);
        return result;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] private static extern int GetClassName(IntPtr hwnd,System.Text.StringBuilder name,int capacity);
    public static int HitTest(IntPtr hwnd,int x,int y) {
        int packed = ((y & 0xffff) << 16) | (x & 0xffff);
        return SendMessage(hwnd,0x0084,IntPtr.Zero,new IntPtr(packed)).ToInt32();
    }
}
'@

function Find-TestMenu {
    return [Gta6masterSmoke]::FindMenu([uint32]$hostProcess.Id)
}

function Wait-Until {
    param([scriptblock]$Condition, [string]$Failure)
    $deadline = [Diagnostics.Stopwatch]::StartNew()
    while ($deadline.Elapsed.TotalSeconds -lt 6) {
        if (& $Condition) { return }
        Start-Sleep -Milliseconds 50
    }
    throw $Failure
}

function Toggle-TestMenu {
    $menu = Find-TestMenu
    if ($menu -eq [IntPtr]::Zero -or -not [Gta6masterSmoke]::PostMessage($menu, 0x8001, [IntPtr]::Zero, [IntPtr]::Zero)) {
        throw 'Could not send the test menu toggle.'
    }
}

function Run-Loader {
    & $Loader @args
    if ($LASTEXITCODE -ne 0) { throw "gta6trainer-cli $args exited $LASTEXITCODE" }
}

$originalLocalAppData = $env:LOCALAPPDATA
$testData = Join-Path ([IO.Path]::GetTempPath()) ('gta6master-smoke-' + [guid]::NewGuid())
$scripts = Join-Path $testData 'gta6master\scripts'
New-Item -ItemType Directory -Path $scripts | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'memory.lua') -Destination $scripts
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'trainer.lua') -Destination $scripts
$env:LOCALAPPDATA = $testData
# The test host sees this key as its HKEY_CURRENT_USER: a new user without any setting.
$testRegistry = 'Software\gta6master-smoke-' + [guid]::NewGuid()
$env:GTA6MASTER_TEST_HKCU = $testRegistry
$settings = "HKCU:\$testRegistry\Software\gta6master"
$hostProcess = $null
$logFile = $null
try {
    $hostProcess = Start-Process -FilePath $TestHost -PassThru
    Wait-Until {
        $hostProcess.Refresh()
        $hostProcess.MainWindowHandle -ne [IntPtr]::Zero
    } 'The test host did not create its window.'
    Run-Loader attach $hostProcess.Id
    Wait-Until { (Find-TestMenu) -ne [IntPtr]::Zero } 'The DLL did not create its menu.'
    if ([Gta6masterSmoke]::IsWindowVisible((Find-TestMenu))) { throw 'Menu should start hidden.' }
    $logFile = Join-Path $env:LOCALAPPDATA "gta6master\logs\gta6master-$($hostProcess.Id).log"
    Wait-Until {
        (Test-Path -LiteralPath $logFile) -and
        (Get-Content -LiteralPath $logFile -Raw).Contains('gta6master menu initialized.')
    } 'gta6master did not write its startup log.'
    Wait-Until {
        (Get-Content -LiteralPath $logFile -Raw).Contains('Memory API smoke passed')
    } 'Lua memory scan, read, or write did not complete in the test host.'
    Wait-Until {
        (Get-Content -LiteralPath $logFile -Raw).Contains('Trainer API smoke passed')
    } 'The Lua trainer option API did not pass in the test host.'

    # A new user gets Ctrl+F1 to Ctrl+F4 for the contact teleports.
    $hotkeys = (Get-ItemProperty -LiteralPath $settings -ErrorAction SilentlyContinue).OptionHotkeys
    if ($hotkeys -ne 'teleport_yasmani=170,teleport_tyrone=171,teleport_randy=172,teleport_moses=173') {
        throw "The default hotkeys of a new user are wrong: '$hotkeys'."
    }

    Toggle-TestMenu
    Wait-Until { [Gta6masterSmoke]::IsWindowVisible((Find-TestMenu)) } 'The menu did not open.'
    $menu = Find-TestMenu
    $bounds = [Gta6masterSmoke+WindowRect]::new()
    if (-not [Gta6masterSmoke]::GetWindowRect($menu,[ref]$bounds)) { throw 'Could not inspect the menu window.' }
    if ([Gta6masterSmoke]::HitTest($menu,$bounds.Left+80,$bounds.Top+20) -ne 2) {
        throw 'The title area did not enable window dragging.'
    }
    if ([Gta6masterSmoke]::HitTest($menu,$bounds.Left+80,$bounds.Top+100) -ne 1) {
        throw 'The menu body should remain available to mouse controls.'
    }
    Toggle-TestMenu
    Wait-Until { -not [Gta6masterSmoke]::IsWindowVisible((Find-TestMenu)) } 'The menu did not close.'
    Toggle-TestMenu
    Wait-Until { [Gta6masterSmoke]::IsWindowVisible((Find-TestMenu)) } 'The menu did not reopen.'
    Toggle-TestMenu
    Wait-Until { -not [Gta6masterSmoke]::IsWindowVisible((Find-TestMenu)) } 'The menu did not close after reopening.'
    Run-Loader detach $hostProcess.Id
    Wait-Until { (Find-TestMenu) -eq [IntPtr]::Zero } 'Detach did not destroy the menu.'
    Wait-Until {
        (Get-Content -LiteralPath $logFile -Raw).Contains('Native runtime stopped.')
    } 'gta6master did not flush its shutdown log.'

    # Hotkeys the player removed do not come back, and who used the trainer before gets none.
    Set-ItemProperty -LiteralPath $settings -Name OptionHotkeys -Value ''
    Run-Loader attach $hostProcess.Id
    Run-Loader detach $hostProcess.Id
    if ((Get-ItemProperty -LiteralPath $settings).OptionHotkeys -ne '') { throw 'Removed hotkeys came back.' }
    Remove-Item -LiteralPath $settings -Recurse
    Set-Content -LiteralPath (Join-Path $testData 'gta6master\logs\gta6master-1.log') -Value 'An older run.'
    Run-Loader attach $hostProcess.Id
    Run-Loader detach $hostProcess.Id
    if ((Get-ItemProperty -LiteralPath $settings -ErrorAction SilentlyContinue).OptionHotkeys) {
        throw 'A player who used the trainer before got the default hotkeys.'
    }
    $hostProcess.Refresh()
    if ($hostProcess.HasExited) { throw 'The test host exited during detach.' }
} catch {
    # The log goes away with the test's folder, and it has the reason.
    if ($logFile -and (Test-Path -LiteralPath $logFile)) { Get-Content -LiteralPath $logFile | Out-Host }
    throw
} finally {
    $env:LOCALAPPDATA = $originalLocalAppData
    if ($hostProcess) {
        $hostProcess.Refresh()
        if (-not $hostProcess.HasExited) {
            [void]$hostProcess.CloseMainWindow()
            if (-not $hostProcess.WaitForExit(3000)) { Stop-Process -Id $hostProcess.Id }
        }
    }
    Remove-Item Env:GTA6MASTER_TEST_HKCU
    if (Test-Path -LiteralPath "HKCU:\$testRegistry") { Remove-Item -LiteralPath "HKCU:\$testRegistry" -Recurse }
    $resolved = (Resolve-Path -LiteralPath $testData).Path
    if ([IO.Path]::GetDirectoryName($resolved) -eq [IO.Path]::GetTempPath().TrimEnd('\')) {
        Remove-Item -LiteralPath $resolved -Recurse -ErrorAction SilentlyContinue
    }
}
