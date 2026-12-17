param([string]$RunnerKind)
$ErrorActionPreference = 'Stop'
if ($RunnerKind -ne 'github-hosted' -or $env:GITHUB_ACTIONS -ne 'true') {
    throw 'Only use disposable Windows runners for this build.'
}

git config --global core.longpaths true
Get-PSDrive C,D -ErrorAction SilentlyContinue | Format-Table Name,Free
