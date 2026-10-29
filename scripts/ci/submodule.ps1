# Checks out the ember submodule (FRaccie/SF4-Ember-Netplay, private) in CI with a read-only deploy key: the job's
# GITHUB_TOKEN reaches only this repository. EMBER_DEPLOY_KEY is the key's private half (the secret of that name); its
# public half is a read-only deploy key on SF4-Ember-Netplay. The key file is deleted after.
$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
if (-not $env:EMBER_DEPLOY_KEY) { throw 'secret EMBER_DEPLOY_KEY is not set: the ember submodule cannot be fetched' }
$key = Join-Path $env:RUNNER_TEMP 'ember-deploy-key'
Set-Content $key ($env:EMBER_DEPLOY_KEY.Trim() + "`n") -NoNewline
try {
    $ssh = "ssh -i '$($key -replace '\\', '/')' -o IdentitiesOnly=yes -o StrictHostKeyChecking=accept-new"
    git -C $root -c "core.sshCommand=$ssh" -c 'url.git@github.com:.insteadOf=https://github.com/' submodule update --init --depth 1 ember
    if ($LASTEXITCODE) { throw 'the ember submodule did not check out' }
} finally {
    Remove-Item $key -Force -ErrorAction SilentlyContinue
}
git -C $root submodule status
