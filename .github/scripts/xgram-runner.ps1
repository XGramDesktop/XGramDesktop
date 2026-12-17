param([string]$RunnerKind)
$ErrorActionPreference = 'Stop'
if ($RunnerKind -ne 'github-hosted' -or $env:GITHUB_ACTIONS -ne 'true') {
    throw 'Only use disposable Windows runners for this build.'
}

git config --global core.longpaths true
$unused = @(
    'C:\Android\android-sdk', 'C:\ghcup', 'C:\cabal', 'C:\vcpkg',
    'C:\Miniconda', 'C:\Program Files\PostgreSQL', 'C:\Program Files\MongoDB',
    'C:\Program Files\MySQL', 'C:\hostedtoolcache\windows\Go',
    'C:\hostedtoolcache\windows\Ruby', 'C:\hostedtoolcache\windows\Java_Temurin-Hotspot_jdk'
)
foreach ($path in $unused) {
    if (!(Test-Path -LiteralPath $path)) { continue }
    $item = Get-Item -LiteralPath $path -Force
    if ($item.LinkType -or $item.FullName -ne $path -or (Resolve-Path -LiteralPath $path).Path -ne $path) {
        continue
    }
    Remove-Item -LiteralPath $item.FullName -Recurse -Force -ErrorAction SilentlyContinue
}
Get-PSDrive C,D -ErrorAction SilentlyContinue | Format-Table Name,Free
