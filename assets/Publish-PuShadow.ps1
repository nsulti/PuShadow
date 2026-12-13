param(
    [Parameter(Mandatory = $true)]
    [string]$Executable,
    [Parameter(Mandatory = $true)]
    [string]$CMake,
    [string]$OutputDirectory = [Environment]::GetFolderPath("DesktopDirectory")
)

$ErrorActionPreference = "Stop"
if (-not $OutputDirectory) {
    throw "Windows did not report a Desktop folder. Set CUSTOM_OUTPUT_DIR to publish elsewhere."
}

$directory = [IO.Directory]::CreateDirectory($OutputDirectory).FullName
$destination = Join-Path $directory "PuShadow.exe"
$source = Get-Item -LiteralPath $Executable
if ($source.FullName -ne $destination) {
    & $CMake -E copy_if_different $source.FullName $destination
    if ($LASTEXITCODE -ne 0) {
        throw "Could not copy PuShadow.exe to $directory"
    }
}

$shell = New-Object -ComObject WScript.Shell
$shortcut = $shell.CreateShortcut((Join-Path $directory "PuShadow.lnk"))
$shortcut.TargetPath = $destination
$shortcut.WorkingDirectory = $directory
$shortcut.Save()
