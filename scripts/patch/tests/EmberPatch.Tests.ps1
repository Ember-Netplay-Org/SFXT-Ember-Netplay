# Pester 5 tests of scripts\patch\EmberPatch.psm1 and of the committed patch\manifest.json. Made-up files only.
#   Invoke-Pester scripts\patch\tests
BeforeAll {
    Import-Module (Join-Path $PSScriptRoot '..\EmberPatch.psm1') -Force
    $script:Root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
    function New-Row([string]$Path, [string]$Text) {
        $bytes = [Text.Encoding]::UTF8.GetBytes($Text)
        [pscustomobject]@{ path = $Path; size = $bytes.Length; sha256 = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($bytes)).ToLowerInvariant() }
    }
}

Describe 'paths and classes' {
    It 'keys paths the way Windows opens them' {
        ConvertTo-SfxtKey 'patch/CMN/Boot\game/const.lua' | Should -Be 'patch\cmn\boot\game\const.lua'
        ConvertTo-SfxtKey '\Resource\X' | Should -Be 'resource\x'
    }
    It 'classes gameplay, content and media files' {
        Get-SfxtFileClass 'patch\CMN\boot\game\const.lua' | Should -Be 'gameplay'
        Get-SfxtFileClass 'resource\CMN\battle\chara\RYU\RYU.bac' | Should -Be 'gameplay'
        Get-SfxtFileClass 'patch\CMN\battle\regulation\latest\MGM\MGM.bcm' | Should -Be 'gameplay'
        Get-SfxtFileClass 'resource\CMN\battle\chara\RYU\RYU_03.obj.emb' | Should -Be 'content'
        Get-SfxtFileClass 'resource\CMN\battle\chara\RYU\sound\RYU_CV_J.acb' | Should -Be 'gameplay'
        Get-SfxtFileClass 'resource\CMN\battle\chara\BLC\sound\BLC_CV2_E.acb' | Should -Be 'gameplay'
        Get-SfxtFileClass 'resource\CMN\battle\chara\RYU\sound\RYU_SE.acb' | Should -Be 'content'
        Get-SfxtFileClass 'resource\CMN\battle\chara\RYU\sound\RYU_CAL_KEN_E.acb' | Should -Be 'content'
        Get-SfxtFileClass 'stream\CMN\movie\opening\xop_01_low.wmv' | Should -Be 'media'
    }
}

Describe 'Compare-SfxtInventory' {
    It 'finds changed, added and removed files, case-insensitively' {
        $a = @((New-Row 'patch\A.lua' 'one'), (New-Row 'resource\B.emz' 'two'), (New-Row 'resource\Gone.emz' 'x'))
        $b = @((New-Row 'PATCH\a.lua' 'one'), (New-Row 'resource\B.emz' 'TWO'), (New-Row 'resource\New.emz' 'y'))
        $d = Compare-SfxtInventory -A $a -B $b
        @($d).Count | Should -Be 3
        ($d | Where-Object path -eq 'resource\B.emz').status | Should -Be 'changed'
        ($d | Where-Object path -eq 'resource\New.emz').status | Should -Be 'added'
        ($d | Where-Object path -eq 'resource\Gone.emz').status | Should -Be 'removed'
        @(Compare-SfxtInventory -A $a -B $b -IncludeSame | Where-Object status -eq 'same').Count | Should -Be 1
    }
}

Describe 'New-EmberManifest' {
    BeforeAll {
        $steam = @((New-Row 'patch\CMN\boot\game\const.lua' 'steam const'), (New-Row 'resource\CMN\x\RYU.bac' 'ryu moves'),
            (New-Row 'resource\CMN\ui\face_old.tex' 'face'), (New-Row 'resource\CMN\ui\same.emz' 'same'), (New-Row 'SFTK.exe' 'exe'))
        $fix = @((New-Row 'patch\CMN\boot\game\const.lua' 'fix const'), (New-Row 'resource\CMN\x\RYU.bac' 'ryu moves'),
            (New-Row 'resource\CMN\ui\face.tex' 'face'), (New-Row 'resource\CMN\ui\same.emz' 'same'), (New-Row 'resource\CMN\chara\MGM\MGM.emo' 'megaman'),
            (New-Row 'patch\CMN\boot\game\const.lua.bak-pre-costumefix' 'old'), (New-Row 'SFTK.exe' 'other exe'))
        $cp = @((New-Row 'patch\CMN\boot\game\const.lua' 'cp const'))
        $script:M = New-EmberManifest -Inventories @{ steam = $steam; fix11 = $fix; cp12 = @{ over = 'steam'; rows = $cp } } -Target 'fix11' -Header ([ordered]@{ format = 1; id = 't'; version = 'E1'; target = 'fix11' })
        $script:ByPath = @{}
        foreach ($f in $M.files) { $ByPath[$f.path] = $f }
    }
    It 'lists what a source lacks, every gameplay file, and nothing else' {
        $ByPath.Keys | Sort-Object | Should -Be @('patch\CMN\boot\game\const.lua', 'resource\CMN\chara\MGM\MGM.emo', 'resource\CMN\ui\face.tex', 'resource\CMN\x\RYU.bac')
    }
    It 'records each source state' {
        $c = $ByPath['patch\CMN\boot\game\const.lua']
        $c.class | Should -Be 'gameplay'
        $c.states.steam.sha256 | Should -Be (New-Row 'x' 'steam const').sha256
        $c.states.cp12.sha256 | Should -Be (New-Row 'x' 'cp const').sha256
        $ByPath['resource\CMN\x\RYU.bac'].states.steam | Should -Be 'target'
        $ByPath['resource\CMN\chara\MGM\MGM.emo'].states.cp12 | Should -Be 'absent'
    }
    It 'finds copy recipes in the player''s own files, once per path' {
        $copy = @($ByPath['resource\CMN\ui\face.tex'].copy)
        $copy.Count | Should -Be 1
        $copy[0].path | Should -Be 'resource\CMN\ui\face_old.tex'
        $ByPath['resource\CMN\chara\MGM\MGM.emo'].Contains('copy') | Should -BeFalse
    }
    It 'round-trips through Write-EmberManifest and Read-EmberManifest' {
        $path = Join-Path $TestDrive 'manifest.json'
        Write-EmberManifest -Manifest $M -Path $path
        $back = Read-EmberManifest -Path $path
        @($back.files).Count | Should -Be 4
        $back.Index['resource\cmn\ui\face.tex'].copy[0].path | Should -Be 'resource\CMN\ui\face_old.tex'
    }
}

Describe 'Get-SfxtVersion' {
    BeforeAll {
        function Write-GameFile([string]$Root, [string]$Path, [string]$Text) {
            $full = Join-Path $Root $Path
            New-Item -ItemType Directory -Force (Split-Path $full -Parent) | Out-Null
            [IO.File]::WriteAllText($full, $Text)
        }
        $steam = @((New-Row 'patch\CMN\boot\game\const.lua' 'steam const'), (New-Row 'resource\CMN\ui\face.tex' 'face 1'), (New-Row 'SFTK.exe' 'steam exe'))
        $fix = @((New-Row 'patch\CMN\boot\game\const.lua' 'fix const!'), (New-Row 'resource\CMN\ui\face.tex' 'face 2'), (New-Row 'resource\CMN\MGM.emo' 'mm'))
        $header = [ordered]@{ format = 1; id = 't'; version = 'E1'; target = 'fix11'; sources = @(@{ id = 'steam' }, @{ id = 'fix11' })
            executables = @(@{ sha256 = (New-Row 'x' 'steam exe').sha256; name = 'test steam'; build = 'Steam'; supported = $true }) }
        $path = Join-Path $TestDrive 'm.json'
        Write-EmberManifest -Manifest (New-EmberManifest -Inventories @{ steam = $steam; fix11 = $fix } -Target 'fix11' -Header $header) -Path $path
        $script:Man = Read-EmberManifest -Path $path
        $script:SteamGame = Join-Path $TestDrive 'steam'
        $script:FixGame = Join-Path $TestDrive 'fix'
        foreach ($r in 'patch\CMN\boot\game\const.lua=steam const', 'resource\CMN\ui\face.tex=face 1', 'SFTK.exe=steam exe') { $p = $r.Split('='); Write-GameFile $SteamGame $p[0] $p[1] }
        foreach ($r in 'patch\CMN\boot\game\const.lua=fix const!', 'resource\CMN\ui\face.tex=face 2', 'resource\CMN\MGM.emo=mm', 'SFTK.exe=fix exe') { $p = $r.Split('='); Write-GameFile $FixGame $p[0] $p[1] }
    }
    It 'tells a Steam install from the target' {
        foreach ($quick in $false, $true) {
            $v = Get-SfxtVersion -Game $SteamGame -Manifest $Man -Quick:$quick
            $v.data | Should -Be 'steam'
            $v.exeName | Should -Be 'test steam'
            $v.exeBuild | Should -Be 'Steam'
            $v.linedUp | Should -Be 0
            $f = Get-SfxtVersion -Game $FixGame -Manifest $Man -Quick:$quick
            $f.data | Should -Be 'fix11'
            $f.exeName | Should -Be 'unknown'
            $f.linedUp | Should -Be $f.files
        }
    }
    It 'calls a mixed folder unknown' {
        Write-GameFile $SteamGame 'resource\CMN\MGM.emo' 'mm'
        (Get-SfxtVersion -Game $SteamGame -Manifest $Man).data | Should -Match '^unknown \(closest steam'
    }
}

Describe 'the committed manifest' {
    BeforeAll { $script:Real = Read-EmberManifest -Path (Join-Path $Root 'patch\manifest.json') }
    It 'is format 1 with the Fix v1.1 target' {
        $Real.format | Should -Be 1
        $Real.target | Should -Be 'fix11'
        @($Real.sources | ForEach-Object id) | Should -Be @('steam', 'cp12', 'fix11')
    }
    It 'has unique paths, SHA-256 hashes, known classes and every source state' {
        $paths = @($Real.files | ForEach-Object { ConvertTo-SfxtKey $_.path })
        ($paths | Select-Object -Unique).Count | Should -Be $paths.Count
        foreach ($f in $Real.files) {
            $f.sha256 | Should -Match '^[0-9a-f]{64}$'
            $f.class | Should -BeIn @('gameplay', 'content', 'media')
            $f.path | Should -Match '^(patch|resource|stream)\\'
            foreach ($s in 'steam', 'cp12') { $f.states.Contains($s) | Should -BeTrue }
        }
    }
    It 'keeps the gameplay data the netplay fingerprint needs' {
        $keys = @($Real.files | Where-Object class -eq 'gameplay' | ForEach-Object { ConvertTo-SfxtKey $_.path })
        $keys | Should -Contain 'patch\cmn\boot\game\const.lua'
        $keys | Should -Contain 'patch\cmn\battle\regulation\latest\mgm\mgm.bac'
        $keys | Should -Contain 'resource\cmn\battle\chara\ryu\sound\ryu_cv_e.acb'
        $keys | Should -Contain 'resource\cmn\battle\chara\blc\sound\blc_cv2_j.acb'
        $keys.Count | Should -BeGreaterThan 700
        # Every file the class rule calls gameplay is listed as gameplay (a rebuild from the census gives the same).
        foreach ($f in $Real.files) { $f.class | Should -Be $(if ((Get-SfxtFileClass $f.path) -eq 'gameplay') { 'gameplay' } else { $f.class }) }
    }
    It 'points every delta at a file in patch\deltas' {
        foreach ($f in $Real.files | Where-Object { $_.Contains('delta') }) {
            Test-Path (Join-Path $Root ('patch\' + $f.delta.file)) | Should -BeTrue
            $f.delta.base | Should -Match '^[0-9a-f]{64}$'
        }
    }
}
