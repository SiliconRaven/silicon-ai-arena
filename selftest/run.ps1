$ErrorActionPreference = 'Stop'
$usage = 'Usage: ./run.ps1 {chain|knockback|smash|dungeon|escort|mech|element|element-teams|siege} [bot-directory] [--dry-run]'
$count = $args.Count
$dry = $count -gt 0 -and $args[-1] -ceq '--dry-run'
if ($dry) { $count-- }
if ($count -lt 1 -or $count -gt 2) { throw $usage }
$game = $args[0]
$files = @('bot.cpp')
$games = 1
$pids = 256
switch -CaseSensitive ($game) {
    'chain' { $pool = @('--entrants','brawler','anchor','whipmaster','--players','4') }
    'knockback' { $pool = @('--entrants','practice','--players','4') }
    'smash' { $pool = @('--entrants','practice','--players','4') }
    'dungeon' { $pool = @('--entrants','practice','--players','2'); $files = @('squad.json') }
    'escort' { $pool = @('--bracket','practice','--focus') }
    'mech' { $pool = @('--bracket','practice','--focus'); $files += 'loadout.json' }
    { $_ -cin 'element','element-teams' } { $pool = @('--entrants','pyro','storm','sage','--players','4') }
    # Two halves, one per side. Every unit is a process of its own.
    'siege' { $pool = @('--entrants','starter','--map','outpost'); $games = 2; $pids = 2048 }
    default { throw $usage }
}
if ($dry) { $pool += '--dry-run' }
$repo = [IO.Path]::GetFullPath("$PSScriptRoot/..")
if (!(Test-Path -LiteralPath "$repo/arena/tournament.py" -PathType Leaf)) {
    $repo = Join-Path $repo 'arena-src'
}
if (!(Test-Path -LiteralPath "$repo/arena/tournament.py" -PathType Leaf)) {
    throw 'Missing arena/tournament.py in .. or ../arena-src. See README.md.'
}
if ($count -eq 2) {
    if (!$args[1] -or $args[1] -like '-*') { throw $usage }
    $bot = (Resolve-Path -LiteralPath $args[1]).ProviderPath
} else {
    $bot = "$repo/games/ai-$game/workspace/my-bot"
}
foreach ($file in $files) {
    if (!(Test-Path -LiteralPath "$bot/$file" -PathType Leaf)) { throw "Missing file: $bot/$file" }
}
if ($repo.Contains(',') -or $bot.Contains(',')) { throw 'Use paths without commas for Docker mounts.' }
$outputDir = [IO.Directory]::CreateDirectory("$repo/output")
if ($outputDir.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Use a real output directory.' }
docker run --rm --pull=never --network=none --cap-drop=ALL --security-opt=no-new-privileges --read-only `
    --tmpfs /tmp:rw,nosuid,nodev,size=512m --tmpfs /arena/output:rw,exec,nosuid,nodev,uid=10001,gid=10001,size=1g `
    --mount "type=bind,src=$repo,dst=/arena,readonly" --mount "type=bind,src=$bot,dst=/bot,readonly" `
    --cpus=2 --memory=3g "--pids-limit=$pids" ai-arena-selftest:707a004 python -m arena.tournament `
    --workers 1 --games $games --seed 1 --game $game --bot /bot @pool
exit $LASTEXITCODE
