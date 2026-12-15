param(
    [ValidateSet("x64", "x86", "all")]
    [string]$Arch = "all"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $MyInvocation.MyCommand.Path

function Build-Arch {
    param([string]$TargetArch)

    $bin = Join-Path $root "tools\$TargetArch\w64devkit\bin"
    $gpp = Join-Path $bin "g++.exe"
    $windres = Join-Path $bin "windres.exe"
    if (!(Test-Path $gpp)) {
        throw "Toolchain not found at $gpp"
    }

    $outDir = Join-Path $root "build\$TargetArch"
    New-Item -ItemType Directory -Path $outDir -Force | Out-Null

    if ($TargetArch -eq "x86") {
        $archFlags = @("-m32", "-march=pentium4", "-msse2", "-mno-sse3", "-mfpmath=sse")
        $resFmt = "pe-i386"
    } else {
        $archFlags = @("-m64", "-march=x86-64")
        $resFmt = "pe-x86-64"
    }

    $defs = @("-DWIN32_LEAN_AND_MEAN", "-DNOMINMAX", "-DUNICODE", "-D_UNICODE", "-D_WIN32_WINNT=0x0601")
    $cxxFlags = @("-std=c++17", "-O2", "-Wall", "-Wextra", "-Wno-unused-parameter", "-finput-charset=UTF-8", "-fexec-charset=UTF-8") + $archFlags + $defs
    $ldBase = $archFlags + @("-s", "-static", "-static-libgcc", "-static-libstdc++", "-Wl,-Bstatic", "-lwinpthread", "-Wl,-Bdynamic")
    $guiLibs = @("-lwinhttp", "-lbcrypt", "-lcomctl32", "-lcomdlg32", "-lshell32", "-lole32", "-luuid", "-ladvapi32", "-lpowrprof", "-lgdi32", "-luser32", "-lpsapi", "-lshlwapi", "-luxtheme")
    $cliLibs = @("-lwinhttp", "-lbcrypt", "-lshell32", "-lole32", "-luuid", "-ladvapi32", "-luser32")

    $commonSrc = @(
        "src\common\utf8.cpp", "src\common\json.cpp", "src\common\hash.cpp",
        "src\common\format.cpp", "src\common\i18n.cpp", "src\common\storage.cpp",
        "src\common\browser_integration.cpp"
    ) | ForEach-Object { Join-Path $root $_ }

    $engineSrc = @(
        "src\engine\rate_limiter.cpp", "src\engine\http_client.cpp", "src\engine\download_task.cpp",
        "src\engine\hls_downloader.cpp", "src\engine\media_downloader.cpp", "src\engine\site_grabber.cpp",
        "src\engine\download_manager.cpp"
    ) | ForEach-Object { Join-Path $root $_ }

    $ipcSrc = @(Join-Path $root "src\ipc\pipe_server.cpp")

    $uiSrc = @(
        "src\ui\ui_helpers.cpp", "src\ui\theme.cpp", "src\ui\icons.cpp", "src\ui\add_dialog.cpp",
        "src\ui\progress_dialog.cpp", "src\ui\options_dialog.cpp", "src\ui\scheduler_dialog.cpp",
        "src\ui\grabber_dialog.cpp", "src\ui\properties_dialog.cpp", "src\ui\drop_target.cpp",
        "src\ui\main_window.cpp"
    ) | ForEach-Object { Join-Path $root $_ }

    # Add toolchain bin to PATH temporarily so g++ finds cc1plus/ld/as cleanly
    $oldPath = $env:PATH
    $env:PATH = "$bin;$oldPath"
    try {
        Write-Output "[$TargetArch] Compiling resources..."
        $resObj = Join-Path $outDir "app_res.o"
        $rcFile = Join-Path $root "src\ui\app.rc"
        & $windres "-F" $resFmt "-i" $rcFile "-o" $resObj
        if ($LASTEXITCODE -ne 0) { throw "windres failed for $TargetArch" }

        Write-Output "[$TargetArch] Building OpenDM.exe..."
        $mainSrc = Join-Path $root "src\main.cpp"
        $appExe = Join-Path $outDir "OpenDM.exe"
        $argsApp = $cxxFlags + @("-municode", "-mwindows", $mainSrc) + $commonSrc + $engineSrc + $ipcSrc + $uiSrc + @($resObj, "-o", $appExe) + $ldBase + $guiLibs
        & $gpp @argsApp
        if ($LASTEXITCODE -ne 0) { throw "g++ failed building OpenDM.exe ($TargetArch)" }

        Write-Output "[$TargetArch] Building OpenDMHost.exe..."
        $hostSrc = Join-Path $root "src\native_host\native_host.cpp"
        $hostExe = Join-Path $outDir "OpenDMHost.exe"
        $argsHost = $cxxFlags + @("-mconsole", $hostSrc) + $ipcSrc + @("-o", $hostExe) + $ldBase + @("-luser32")
        & $gpp @argsHost
        if ($LASTEXITCODE -ne 0) { throw "g++ failed building OpenDMHost.exe ($TargetArch)" }

        Write-Output "[$TargetArch] Building OpenDMTests.exe..."
        $testSrc = Join-Path $root "tests\test_engine.cpp"
        $testExe = Join-Path $outDir "OpenDMTests.exe"
        $argsTest = $cxxFlags + @("-mconsole", $testSrc) + $commonSrc + $engineSrc + $ipcSrc + @("-o", $testExe) + $ldBase + $cliLibs
        & $gpp @argsTest
        if ($LASTEXITCODE -ne 0) { throw "g++ failed building OpenDMTests.exe ($TargetArch)" }

        Write-Output "[$TargetArch] Packing installer payload..."
        $packPy = Join-Path $root "scripts\pack_installer_payload.py"
        $payloadBin = Join-Path $outDir "installer_payload.bin"
        & python $packPy $root $outDir $payloadBin
        if ($LASTEXITCODE -ne 0) { throw "pack_installer_payload.py failed ($TargetArch)" }

        Write-Output "[$TargetArch] Compiling installer resources..."
        $instResObj = Join-Path $outDir "installer_res.o"
        $instRcFile = Join-Path $root "src\installer\installer.rc"
        & $windres "-F" $resFmt "--include-dir" $outDir "-i" $instRcFile "-o" $instResObj
        if ($LASTEXITCODE -ne 0) { throw "windres failed compiling installer.rc ($TargetArch)" }

        Write-Output "[$TargetArch] Building OpenDM-Setup-$TargetArch.exe..."
        $instSrc = @(
            "src\installer\installer.cpp", "src\common\utf8.cpp", "src\common\i18n.cpp",
            "src\common\browser_integration.cpp", "src\ui\ui_helpers.cpp", "src\ui\theme.cpp"
        ) | ForEach-Object { Join-Path $root $_ }
        $setupExe = Join-Path $outDir "OpenDM-Setup-$TargetArch.exe"
        $instLibs = @("-lcomctl32", "-lcomdlg32", "-lshell32", "-lole32", "-luuid", "-ladvapi32", "-lgdi32", "-luser32", "-lshlwapi", "-luxtheme")
        $argsInst = $cxxFlags + @("-municode", "-mwindows") + $instSrc + @($instResObj, "-o", $setupExe) + $ldBase + $instLibs
        & $gpp @argsInst
        if ($LASTEXITCODE -ne 0) { throw "g++ failed building OpenDM-Setup-$TargetArch.exe" }
    } finally {
        $env:PATH = $oldPath
    }

    Write-Output "[$TargetArch] Build succeeded:"
    Get-Item (Join-Path $outDir "*.exe") | Select-Object Name, Length | Format-Table -AutoSize
}

if ($Arch -eq "all" -or $Arch -eq "x64") { Build-Arch -TargetArch "x64" }
if ($Arch -eq "all" -or $Arch -eq "x86") { Build-Arch -TargetArch "x86" }

Write-Output "[Store] Packaging Chrome/Edge/Firefox Store extension archives..."
$storeScript = Join-Path $root "scripts\package_store_extensions.py"
$storeOutDir = Join-Path $root "build\store"
& python $storeScript $root $storeOutDir
if ($LASTEXITCODE -ne 0) { throw "package_store_extensions.py failed" }
