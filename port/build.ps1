param(
    [Parameter(Position = 0)][string]$Game,
    [Parameter(Position = 1)][string]$Result,
    [string]$Icon
)

$Root = $PSScriptRoot
$Image = 'tlou-nx-build'
$Work = 'tlou-nx-work'
$Checker = 'python:3.12-alpine'

function Stop-Build([string[]]$Lines) {
    Write-Host ''
    $Lines | ForEach-Object { Write-Host $_ -ForegroundColor Red }
    exit 1
}

function Get-Drive([string]$Path) {
    [IO.Path]::GetPathRoot($Path)
}

function Test-Image([string]$Name) {
    docker image inspect $Name 2>$null | Out-Null
    $LASTEXITCODE -eq 0
}

if (-not $Game -and -not $Icon) {
    Write-Host @'
Builds The Last of Us Remastered for the Switch from your own copy of the game.

  powershell -ExecutionPolicy Bypass -File build.ps1 "D:\your game" ["E:\folder for the result"]

The first folder holds the files of your game, CUSA00557 with update 1.11
(docs/building.md, "Your game files"). Without a second folder the result goes to out\ here.
If the build stops, run the same command again: it goes on from where it was.

After it, if you want an icon on the HOME menu, with the keys of your own console:

  powershell -ExecutionPolicy Bypass -File build.ps1 -Icon "D:\prod.keys" [-Result "E:\folder for the result"]
'@
    exit 2
}

if ($Icon) {
    $Icon = $Icon.Trim('"')
    if (-not (Test-Path -LiteralPath $Icon -PathType Leaf)) {
        Stop-Build "There is no such file: $Icon", 'Give the path to prod.keys, the keys of your own console.'
    }
    $keys = Get-Item -LiteralPath $Icon
    if ($keys.Name -ne 'prod.keys') { Stop-Build 'The file with the keys must have the name prod.keys.' }
} else {
    $Game = $Game.Trim('"')
    if (-not (Test-Path -LiteralPath $Game -PathType Container)) {
        Stop-Build "There is no such folder: $Game", 'Write the whole path in quotes, for example "D:\The Last of Us".'
    }
    $Game = (Get-Item -LiteralPath $Game).FullName
}
if (-not $Result) { $Result = Join-Path $Root 'out' }
$Result = [IO.Directory]::CreateDirectory($Result.Trim('"')).FullName

if (-not (Get-Command docker -ErrorAction SilentlyContinue)) {
    Stop-Build 'Docker is not installed. Install Docker Desktop, start it and run this command again:',
        '  https://docs.docker.com/desktop/setup/install/windows-install/'
}
$system = docker version -f '{{.Server.Os}}' 2>$null
if ($LASTEXITCODE -ne 0) {
    Stop-Build 'Docker is installed but not running. Start Docker Desktop, wait until it says that it is running,',
        'and run this command again.'
}
if ($system -ne 'linux') {
    Stop-Build 'Docker is set to Windows containers. Right-click its icon near the clock, choose',
        '"Switch to Linux containers..." and run this command again.'
}

$folders = '--mount', "type=bind,source=$Root,target=/src,readonly", '--mount', "type=bind,source=$Result,target=/out",
    '--mount', "type=volume,source=$Work,target=/work"
$ready = Test-Image $Image

if ($Icon) {
    if (-not $ready) { Stop-Build 'Build the game first, then its icon.' }
    docker run --rm --init @folders --mount "type=bind,source=$($keys.DirectoryName),target=/keys,readonly" $Image icon
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    Write-Host ''
    Write-Host 'Ready. Install the .nsp file from this folder on your Switch:'
    Write-Host "  $(Join-Path $Result 'sd')"
    Write-Host 'Never give this file or your keys to anyone.'
    exit 0
}

if (docker ps -q --filter "name=^$Image$") {
    Write-Host 'A build is already running, here it is:'
    docker attach $Image
    exit $LASTEXITCODE
}

$folders += '--mount', "type=bind,source=$Game,target=/data,readonly"
$dockerDrive = Get-Drive ([Environment]::GetFolderPath('LocalApplicationData'))
$dockerFree = ([IO.DriveInfo]$dockerDrive).AvailableFreeSpace
$same = [int]((Get-Drive $Result) -eq $dockerDrive)

Write-Host 'Checking your game files and the free space...'
if (-not (Test-Image $Checker)) {
    docker pull -q $Checker | Out-Null
    if ($LASTEXITCODE -ne 0) {
        Stop-Build 'Could not download from Docker Hub. Check your internet connection and run the same command again.'
    }
}
docker run --rm @folders -e PYTHONDONTWRITEBYTECODE=1 -e "DOCKER_FREE=$dockerFree" -e "SAME_DISK=$same" -e "IMAGE_READY=$([int]$ready)" `
    $Checker python3 /src/tools/docker/game_folder.py check /data /work /out
if ($LASTEXITCODE -eq 125) {
    Stop-Build 'Docker could not open one of the folders:', "  $Root", "  $Game", "  $Result",
        'Put them on a disk of this computer, not on a network drive.'
}
if ($LASTEXITCODE -ne 0) { exit 1 }

if (-not $ready) { Write-Host 'Preparing the build tools. This happens once and needs the internet.' }
docker build -t $Image (Join-Path $Root 'tools/docker')
if ($LASTEXITCODE -ne 0) {
    Stop-Build 'Could not prepare the build tools. Check your internet connection and run the same command again:',
        'it goes on from where it stopped.'
}

Write-Host 'Building. The first time takes hours. To stop, press Ctrl+C: the same command goes on later.'
$window = @()
if (-not [Console]::IsInputRedirected -and -not [Console]::IsOutputRedirected) { $window = @('-it') }
$logs = Join-Path $Result 'logs'
docker run --rm --init --name $Image @window @folders -e JOBS -e "LOGS_NAME=$logs" $Image card
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$card = Join-Path (Join-Path $Result 'sd') 'switch'
Write-Host ''
Write-Host 'Ready. Copy this folder to the root of your SD card:'
Write-Host "  $card"
Write-Host 'Then start the game (docs/building.md, "Install"). An icon on the HOME menu makes it faster:'
Write-Host '  powershell -ExecutionPolicy Bypass -File build.ps1 -Icon "D:\prod.keys"'
