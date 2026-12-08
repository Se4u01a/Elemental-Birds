param(
    [Parameter(Position = 0)]
    [ValidateSet("check", "invariants", "test", "build", "compile-commands", "deploy", "package")]
    [string]$Action = "check",

    [ValidateSet("debug", "releasedbg", "release")]
    [string]$Mode = "releasedbg",

    [switch]$Diagnostics,

    [switch]$OverwriteConfigs,

    [string]$CommonLib = $(if ($env:CommonLibSSE_NG) { $env:CommonLibSSE_NG } elseif ($env:CommonLibSSE_NG_DIR) { $env:CommonLibSSE_NG_DIR } else { "D:/Games/Issen/CommonLibSSE-NG" }),

    [string]$DeployDir = $(if ($env:FIREBIRD_MO2_MOD) { $env:FIREBIRD_MO2_MOD } else { "D:\Games\stb\[F9] Mod Organizer\mods\Firebird" })
)

$ErrorActionPreference = "Stop"
$ProjectRoot = Split-Path -Parent $PSScriptRoot

function Invoke-Step {
    param(
        [string]$Label,
        [scriptblock]$Body
    )
    Write-Host "==> $Label"
    & $Body
    if ($LASTEXITCODE -ne 0) {
        throw "Step failed ($LASTEXITCODE): $Label"
    }
}

function Ensure-XmakeConfigured {
    $diagFlag = if ($Diagnostics) { "y" } else { "n" }
    Invoke-Step "Configuring xmake (mode=$Mode, diagnostics=$diagFlag)" {
        xmake f -p windows -a x64 -m $Mode "--commonlib=$CommonLib" "--diagnostics=$diagFlag" -y
    }
}

function Run-Invariants {
    Invoke-Step "Running fast auto-invariants" {
        python (Join-Path $ProjectRoot "tools\CheckInvariants.py")
    }
}

function Run-UnitTests {
    Ensure-XmakeConfigured
    $targets = @(
        "Firebird.FlightMathTests",
        "Firebird.CoverageTests",
        "Firebird.NavigationTests",
        "Firebird.ConfigTests",
        "Firebird.ApiTests"
    )
    Invoke-Step "Building unit tests" {
        xmake build @targets
    }
    foreach ($t in $targets) {
        Invoke-Step "Running $t" {
            xmake run $t
        }
    }
}

function Run-Build {
    Ensure-XmakeConfigured
    Invoke-Step "Building Firebird SKSE plugin" {
        xmake build Firebird
    }
}

function Run-CompileCommands {
    Ensure-XmakeConfigured
    Invoke-Step "Generating compile_commands.json" {
        xmake project -k compile_commands
    }
}

function Get-BinaryDir {
    if ($Diagnostics) {
        return Join-Path $ProjectRoot ("build\diagnostics\windows\x64\" + $Mode)
    }
    return Join-Path $ProjectRoot ("build\windows\x64\" + $Mode)
}

function Copy-ContentTree {
    param(
        [string]$SubFolder,
        [string]$TargetRoot
    )
    $srcDir = Join-Path (Join-Path $ProjectRoot "content") $SubFolder
    if (!(Test-Path -LiteralPath $srcDir)) {
        return
    }
    Get-ChildItem -LiteralPath $srcDir -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($srcDir.Length).TrimStart('\', '/')
        $destFile = Join-Path (Join-Path $TargetRoot $SubFolder) $rel
        $destDir = Split-Path -Parent $destFile
        $null = New-Item -ItemType Directory -Force -Path $destDir
        Copy-Item -LiteralPath $_.FullName -Destination $destFile -Force
    }
}

function Copy-ContentAssets {
    param([string]$TargetRoot)
    Copy-ContentTree -SubFolder "meshes" -TargetRoot $TargetRoot
    Copy-ContentTree -SubFolder "textures" -TargetRoot $TargetRoot
}

function Deploy-ConfigFile {
    param(
        [string]$Source,
        [string]$Destination
    )
    if (!(Test-Path -LiteralPath $Destination)) {
        Copy-Item -LiteralPath $Source -Destination $Destination -Force
        Write-Host "  Installed config: $Destination"
        return
    }
    if ($OverwriteConfigs) {
        $backup = $Destination + ".bak"
        Copy-Item -LiteralPath $Destination -Destination $backup -Force
        Copy-Item -LiteralPath $Source -Destination $Destination -Force
        Write-Host "  Overwrote config (backup: $backup): $Destination"
        return
    }
    Write-Host "  Preserved existing config: $Destination"
}

function Run-Deploy {
    $binDir = Get-BinaryDir
    $dll = Join-Path $binDir "Firebird.dll"
    $pdb = Join-Path $binDir "Firebird.pdb"
    if (!(Test-Path -LiteralPath $dll)) {
        throw "Built binary not found: $dll. Run '.\tools\Dev.ps1 build' first."
    }

    $pluginsDir = Join-Path $DeployDir "SKSE\Plugins"
    $jsonDir = Join-Path $pluginsDir "Firebird"
    $scriptsSrcDir = Join-Path $DeployDir "Scripts\Source"
    $null = New-Item -ItemType Directory -Force -Path $pluginsDir, $jsonDir, $scriptsSrcDir

    Copy-Item -LiteralPath $dll -Destination $pluginsDir -Force
    if (Test-Path -LiteralPath $pdb) {
        Copy-Item -LiteralPath $pdb -Destination $pluginsDir -Force
    }
    Deploy-ConfigFile -Source (Join-Path $ProjectRoot "config\Firebird.ini") -Destination (Join-Path $pluginsDir "Firebird.ini")
    Get-ChildItem -LiteralPath (Join-Path $ProjectRoot "config\Firebird") -Filter "*.json" -File | ForEach-Object {
        Deploy-ConfigFile -Source $_.FullName -Destination (Join-Path $jsonDir $_.Name)
    }
    $psc = Join-Path $ProjectRoot "scripts\source\FirebirdAPI.psc"
    if (Test-Path -LiteralPath $psc) {
        Copy-Item -LiteralPath $psc -Destination $scriptsSrcDir -Force
    }

    $esp = Join-Path $ProjectRoot "content\FirebirdSpell.esp"
    if (Test-Path -LiteralPath $esp) {
        Copy-Item -LiteralPath $esp -Destination $DeployDir -Force
    }
    Copy-ContentAssets -TargetRoot $DeployDir

    $archivedAssets = @(
        "meshes\Firebird\FrostOwl.nif",
        "textures\Firebird\FrostOwl.dds",
        "textures\Firebird\FrostOwl_n.dds"
    )
    foreach ($relAsset in $archivedAssets) {
        $stalePath = Join-Path $DeployDir $relAsset
        if (Test-Path -LiteralPath $stalePath) {
            Remove-Item -LiteralPath $stalePath -Force
        }
    }

    Write-Host "Deployed Firebird to: $DeployDir"
}

function Run-Package {
    $binDir = Get-BinaryDir
    $dll = Join-Path $binDir "Firebird.dll"
    if (!(Test-Path -LiteralPath $dll)) {
        throw "Built binary not found: $dll. Run '.\tools\Dev.ps1 build' first."
    }

    $variant = if ($Diagnostics) { "Diagnostics" } else { "Release" }
    $stage = Join-Path $ProjectRoot ("dist\" + $variant)
    if (Test-Path -LiteralPath $stage) {
        Remove-Item -LiteralPath $stage -Recurse -Force
    }

    $pluginsDir = Join-Path $stage "SKSE\Plugins"
    $jsonDir = Join-Path $pluginsDir "Firebird"
    $scriptsDir = Join-Path $stage "Scripts"
    $scriptsSrcDir = Join-Path $scriptsDir "Source"
    $sdkIncludeDir = Join-Path $stage "SDK\include\Firebird"
    $sdkRootDir = Join-Path $stage "SDK"
    $null = New-Item -ItemType Directory -Force -Path $pluginsDir, $jsonDir, $scriptsSrcDir, $sdkIncludeDir

    Copy-Item -LiteralPath $dll -Destination $pluginsDir -Force
    Copy-Item -LiteralPath (Join-Path $ProjectRoot "config\Firebird.ini") -Destination $pluginsDir -Force
    Get-ChildItem -LiteralPath (Join-Path $ProjectRoot "config\Firebird") -Filter "*.json" -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $jsonDir -Force
    }

    $psc = Join-Path $ProjectRoot "scripts\source\FirebirdAPI.psc"
    if (!(Test-Path -LiteralPath $psc)) {
        throw "Required Papyrus API source missing: $psc"
    }
    Copy-Item -LiteralPath $psc -Destination $scriptsSrcDir -Force
    $papyrusc = if ($env:SKYRIMTOOLS_PAPYRUSC) { $env:SKYRIMTOOLS_PAPYRUSC } else { "D:\Games\SkyrimTools\scripts\papyrus\papyrusc.py" }
    if (!(Test-Path -LiteralPath $papyrusc)) {
        throw "Required Papyrus compiler not found: $papyrusc (set SKYRIMTOOLS_PAPYRUSC to override)"
    }
    Invoke-Step "Compiling FirebirdAPI.psc to PEX" {
        python $papyrusc compile $psc -o $scriptsDir
    }
    $pex = Join-Path $scriptsDir "FirebirdAPI.pex"
    if (!(Test-Path -LiteralPath $pex)) {
        throw "Compiled Papyrus script missing after compilation: $pex"
    }

    Get-ChildItem -LiteralPath (Join-Path $ProjectRoot "include\Firebird") -File | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $sdkIncludeDir -Force
    }
    $devApiDoc = Join-Path $ProjectRoot "docs\DEVELOPER_API.md"
    if (Test-Path -LiteralPath $devApiDoc) {
        Copy-Item -LiteralPath $devApiDoc -Destination $sdkRootDir -Force
    }

    Copy-Item -LiteralPath (Join-Path $ProjectRoot "README.md") -Destination $stage -Force

    $esp = Join-Path $ProjectRoot "content\FirebirdSpell.esp"
    if (Test-Path -LiteralPath $esp) {
        Copy-Item -LiteralPath $esp -Destination $stage -Force
    }
    Copy-ContentAssets -TargetRoot $stage

    $xmakeText = Get-Content -LiteralPath (Join-Path $ProjectRoot "xmake.lua") -Raw
    $match = [regex]::Match($xmakeText, 'set_version\("([0-9]+\.[0-9]+\.[0-9]+)"\)')
    if (!$match.Success) {
        throw "Could not determine version from xmake.lua"
    }
    $version = $match.Groups[1].Value
    $archive = Join-Path $ProjectRoot ("dist\Firebird-" + $version + "-" + $variant + ".zip")
    Invoke-Step "Packaging full, standalone runtime, and Firebird content archives atomically" {
        python (Join-Path $ProjectRoot "tools\SplitPackage.py") $stage $version
    }
    Write-Host "Packaged archives for version $version ($variant): $archive"
}

Push-Location -LiteralPath $ProjectRoot
try {
    switch ($Action) {
        "invariants" {
            Run-Invariants
        }
        "test" {
            Run-UnitTests
        }
        "build" {
            Run-Build
        }
        "compile-commands" {
            Run-CompileCommands
        }
        "deploy" {
            Run-Deploy
        }
        "package" {
            Run-Package
        }
        "check" {
            Run-Invariants
            Run-UnitTests
            Invoke-Step "Building author profile validator" { xmake build Firebird.ValidateProfile }
            $validator = Join-Path (Get-BinaryDir) "Firebird.ValidateProfile.exe"
            Invoke-Step "Validating runtime config bundle and INI with Firebird.ValidateProfile" {
                & $validator --ini (Join-Path $ProjectRoot "config\Firebird.ini")
                if ($LASTEXITCODE -ne 0) {
                    return
                }
                Get-ChildItem -LiteralPath (Join-Path $ProjectRoot "config\Firebird") -Filter "*.json" -File | ForEach-Object {
                    & $validator $_.FullName
                    if ($LASTEXITCODE -ne 0) {
                        throw "Profile validation failed for $($_.Name)"
                    }
                }
            }
            Invoke-Step "Checking spell factory" { python tests/SpellFactoryTests.py $validator }
            Run-Build
            $builtDll = Join-Path (Get-BinaryDir) "Firebird.dll"
            Invoke-Step "Verifying Firebird.dll PE exports" {
                python (Join-Path $ProjectRoot "tools\CheckInvariants.py") --check-dll $builtDll
            }
            Run-CompileCommands
        }
    }
}
finally {
    Pop-Location
}
