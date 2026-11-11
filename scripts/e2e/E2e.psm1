using module .\Flow.psm1
# The e2e harness on one PC (TEST_PLAN §5.2-§5.8, adapted to BUILD_PLAN D7 and I11): the run plan from matrix.json,
# the run folder and per-instance sfxt.env, the optional hub, starting the launcher per instance, the live IO the
# flows run on, the receipts (provenance.json, artifacts.json, results.json) and stopping only what it started.
#
# Run folder: out\e2e\<stamp>-<scenario>[-<cell>]\
#   plan.json provenance.json artifacts.json results.json verdict.json hub.log
#   i<n>\bin\    the package, unzipped, plus sfxt.env (the launcher reads it beside itself)
#   i<n>\data\   SFXT_DATA_DIR: sfxt.log, xlive.log, press.txt, shots\
#   i<n>\dumps\  crash dumps found for the instance at the end
Set-StrictMode -Version 3.0
Import-Module (Join-Path $PSScriptRoot 'GameWindow.psm1')
Import-Module (Join-Path $PSScriptRoot 'Verdict.psm1')   # ConvertFrom-E2eImpair checks matrix.json's impairments

$script:LauncherExe = 'sfxt-ember-launcher.exe'
$script:BridgeExe = 'sfxt-bridge.exe'
# What a package must hold for a run; xlive.dll only when the instances load Ember's (SFXT_XLIVE=ember, D24). The bridge
# always: the harness runs it as the hub, and in bridge transport each sidecar spawns it from its own folder.
$script:PackageFiles = $script:LauncherExe, 'SfxtSidecar.dll', $script:BridgeExe
# I4: the room's real loopback ports run from B to B+15 (link, GGPO B+9, B+10+s for six seats).
$script:PortSpan = 16
$script:GameExe = 'SFTK.exe'
# How long a hub gets to print STATS after its stdin closes (I5: "close = leave").
$script:HubExitMs = 5000
# How long Stop-E2eBridge.ps1 gets per game: its own 8 s wait for the bridge and its STATS line, plus a pwsh start.
$script:BridgeStopMs = 25000
$script:StopBridgeScript = Join-Path $PSScriptRoot 'Stop-E2eBridge.ps1'

# --- the plan ----------------------------------------------------------------------------------------------------

function Read-E2eMatrix {
    param([string]$Path = (Join-Path $PSScriptRoot 'matrix.json'))
    Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json -AsHashtable
}

function Get-E2ePortBase([hashtable]$Matrix, [int]$Instance) { $Matrix.ports.base + $Matrix.ports.stride * $Instance }


function Get-E2eInstanceEnv {
    <#
    The sfxt.env of one instance (I11), in a fixed order. ${name} values (a guest's ticket) are filled in at launch,
    from the variables the flows emit.
    #>
    param([hashtable]$Matrix, [hashtable]$Scenario, [hashtable]$Cell, [int]$Instance, [string]$Run, [hashtable]$Extra = @{},
        [string]$DataDir = (Join-Path $Run "i$Instance\data"),   # another machine's instance: its folder there
        [int]$PortBase = (Get-E2ePortBase $Matrix $Instance),    # an instance group's slot has its own (matrix.json groups)
        [int]$HubLink = $Matrix.ports.hubLink)
    $values = [ordered]@{
        SFXT_DATA_DIR = $DataDir
        SFXT_BRIDGE_LOG = '1' # the sidecar tees the bridge's stdout to <data>\bridge.log (the verdict's bridge stats)
        SFXT_INSTANCE = "$Instance"
        SFXT_NAME = "E2E-$Instance"
        SFXT_BRIDGE_PORT = "$PortBase"
        # 2V2-FIX: the room expects every instance (seats 0..n-1); its host starts the first match once they are in it.
        SFXT_ROOM_MEMBERS = "$(@($Scenario.roles).Count)"
    }
    if ($Scenario.transport -eq 'hub') {
        # D7: one hub for every instance on this PC; it seats each one where asked, so seat = instance.
        $values.SFXT_LINK_PORT = "$HubLink"
        $values.SFXT_ROOM = 'hub'
        $values.SFXT_SEAT = "$Instance"
    } else {
        # Bridge mode: the host's bridge hands out a ticket the guests start with (the host flow emits it).
        $values.SFXT_ROOM = if ($Instance -eq 0) { 'host' } else { 'join:${ticket}' }
        # On one PC the bridges meet on loopback only; across machines Iroh finds the way (LAN, else a relay).
        # Across machines the host would also store a room code in the real service; no scenario joins by it (the
        # guests take ${ticket}), so the code goes to a loopback port nothing answers on (the host prints
        # CODE-ERROR short_unavailable and keeps retrying, harmlessly). A scenario's env can set it back.
        if (-not $Scenario['machines']) { $values.SFXT_BRIDGE_ARGS = '--local' }
        else { $values.SFXT_SHORT_SERVICE = 'http://127.0.0.1:9/s/v1/' }
        $impair = Get-E2eMemberImpair $Cell $Instance
        if ($impair) {
            $values.SFXT_IMPAIR = $impair
            $values.SFXT_IMPAIR_SEED = "$($Cell['seed'])"
        }
    }

    # A scenario's envBySeat (2V2): one instance's own variables, e.g. SFXT_BOT_IDLE so a scenario knows who wins.
    $bySeat = if ($Scenario['envBySeat'] -and $Scenario['envBySeat'].Contains("$Instance")) { $Scenario['envBySeat']["$Instance"] } else { $null }
    foreach ($source in $Matrix['env'], $Scenario['env'], $bySeat, $Cell['env'], $Extra) {
        if (-not $source) { continue }
        foreach ($k in $source.Keys | Sort-Object) { $values[$k] = [string]$source[$k] }
    }
    return $values
}

# The I7 config one member's bridge applies (bridge mode): the cell's per-seat rule, else its rule for everyone.
function Get-E2eMemberImpair([hashtable]$Cell, [int]$Seat) {
    if ($Cell['impairBySeat'] -and $Cell['impairBySeat'].Contains("$Seat")) { return [string]$Cell['impairBySeat']["$Seat"] }
    return [string]$Cell['impair']
}

# A machine's instance groups (matrix.json machines.<m>.groups), by name: each @{ slots; lock; hubLink }.
function Get-E2eMachineGroups([System.Collections.IDictionary]$Machine) {
    $groups = [ordered]@{}
    if (-not $Machine['groups']) { return $groups }
    foreach ($name in @($Machine.groups.Keys | Sort-Object)) {
        if ($Machine.groups[$name] -is [System.Collections.IDictionary]) { $groups[$name] = $Machine.groups[$name] }
    }
    return $groups
}

function Resolve-E2ePlan {
    <#
    Everything a run needs, from matrix.json: instances (role, seat, ports, flows, env), the hub, and what the verdict
    judges against (battles, expect-held, drop, the impairment per origin). Written as plan.json. The run folder is
    <OutDir>\<Stamp>-<scenario>, with -<cell> when the cell is not the scenario's first.
    battles is the cell's matches (1 unless matrix.json cells.<c>.matches or scenarios.<s>.matchesByCell say more) when that is
    fewer than the scenario's.
    -Group runs every game on one machine's instance group (matrix.json machines.<m>.groups): its slots' game copies,
    package folders, ports, task names and tiles, its hub link port and its lock. Without it a run on another machine
    takes that whole machine: its lock, then every group's (locks).
    #>
    param(
        [Parameter(Mandatory)][hashtable]$Matrix,
        [Parameter(Mandatory)][string]$Scenario,
        [string]$Cell,
        [Parameter(Mandatory)][string]$OutDir,
        [Parameter(Mandatory)][string]$Stamp,
        [hashtable]$ExtraEnv = @{},
        [string]$Group
    )
    if (-not $Matrix.scenarios.ContainsKey($Scenario)) { throw "unknown scenario '$Scenario' (one of: $(($Matrix.scenarios.Keys | Sort-Object) -join ', '))" }
    $sc = $Matrix.scenarios[$Scenario]
    $defaultCell = @($sc.cells)[0]
    if (-not $Cell) { $Cell = $defaultCell }
    if ($Cell -notin $sc.cells) { throw "scenario '$Scenario' does not run cell '$Cell' (it runs: $($sc.cells -join ', '))" }
    if (-not $Matrix.cells.ContainsKey($Cell)) { throw "matrix.json has no cell '$Cell'" }
    $Run = Join-Path $OutDir $(if ($Cell -eq $defaultCell) { "$Stamp-$Scenario" } else { "$Stamp-$Scenario-$Cell" })
    $c = $Matrix.cells[$Cell]
    if ($sc.transport -notin 'hub', 'bridge') { throw "scenario '$Scenario': transport '$($sc.transport)' (hub or bridge)" }
    # Every online battle runs on GGPO (no switch, no native netcode): a scenario has no netcode to choose.
    if ($sc.Contains('netcode')) { throw "scenario '$Scenario': 'netcode' is gone (every online battle runs on GGPO)" }
    if ($sc.transport -eq 'hub' -and $c['impairBySeat']) {
        throw "cell '$Cell' impairs per seat, which needs a bridge per member; scenario '$Scenario' runs on the hub"
    }
    $roles = @($sc.roles)
    if ($roles.Count -lt 1 -or $roles.Count -gt $Matrix.maxInstances) { throw "scenario '$Scenario': 1..$($Matrix.maxInstances) instances" }

    # The verdict needs each impairment with the seat whose bridge applies it (I7: at the origin).
    $impair = @()
    if ($sc.transport -eq 'hub') {
        if ($c['impair']) { $impair += @{ origin = '*'; config = [string]$c['impair'] } }
    } else {
        for ($i = 0; $i -lt $roles.Count; $i++) {
            $cfg = Get-E2eMemberImpair $c $i
            if ($cfg) { $impair += @{ origin = "$i"; config = $cfg } }
        }
    }
    # Checked when the plan is made, not when a bridge meets them minutes later.
    foreach ($r in $impair) { [void](ConvertFrom-E2eImpair -Config $r.config) }

    # Two-machine scenarios name each instance's machine: 'dev' (this PC) or a matrix.json machine (TestPc.psm1).
    # @() outside the if: an if's value of one machine would unroll to a bare string (lobby-pc).
    $machines = @(if ($sc['machines']) { $sc.machines } else { $roles | ForEach-Object { 'dev' } })
    if ($machines.Count -ne $roles.Count) { throw "scenario '$Scenario': one machine per role" }
    # A hub serves one machine's loopback: every instance on the same machine (the hub runs there, TestPc.psm1 when that
    # is not this PC). Across machines the instances need bridges.
    $oneMachine = @($machines | Sort-Object -Unique).Count -eq 1
    if ($sc['machines'] -and $sc.transport -ne 'bridge' -and -not $oneMachine) { throw "scenario '$Scenario': instances on several machines need bridges" }
    # An instance group: every game on that one machine, no more of them than the group has slots.
    $grp = $null
    if ($Group) {
        if (-not $oneMachine -or $machines[0] -eq 'dev') { throw "scenario '$Scenario': -Group needs every game on one other machine (it runs on $(($machines | Sort-Object -Unique) -join ', '))" }
        $groups = Get-E2eMachineGroups $Matrix.machines[$machines[0]]
        if (-not $groups.Contains($Group)) { throw "machine '$($machines[0])' has no instance group '$Group' (matrix.json groups: $(@($groups.Keys) -join ', '))" }
        $grp = $groups[$Group]
        if ($roles.Count -gt @($grp.slots).Count) { throw "scenario '$Scenario': $($roles.Count) games, and group '$Group' has $(@($grp.slots).Count) slots: it needs the whole machine (no -Group)" }
    }
    $hubLink = if ($grp) { [int]$grp.hubLink } else { [int]$Matrix.ports.hubLink }
    $instances = for ($i = 0; $i -lt $roles.Count; $i++) {
        $remote = $null
        $portBase = Get-E2ePortBase $Matrix $i
        if ($machines[$i] -ne 'dev') {
            if (-not $Matrix['machines'] -or -not $Matrix.machines.ContainsKey($machines[$i])) { throw "scenario '$Scenario': matrix.json has no machine '$($machines[$i])'" }
            $mc = $Matrix.machines[$machines[$i]]
            $remoteRun = Join-Path $mc.binRoot "e2e\$(Split-Path $Run -Leaf)"
            # This game's place on the machine: the k-th of the run there, in a group the group's k-th slot. The slot keys
            # what is fixed there (package folder, port base, task names, firewall rule): for a whole-machine run it is
            # the instance index, as before groups.
            $k = @($machines[0..$i] | Where-Object { $_ -eq $machines[$i] }).Count - 1
            $slot = if ($grp) { [int]@($grp.slots)[$k] } else { $i }
            if ($grp) { $portBase = Get-E2ePortBase $Matrix $slot }
            $remote = [ordered]@{
                machine = $machines[$i]; ssh = $mc.ssh; user = $mc.user; gameDir = $mc.gameDir; lock = $(if ($grp) { $grp.lock } else { $mc.lock })
                slot = $slot
                # The package goes to a fixed folder per instance, not into the run: Windows Firewall allows the bridge by
                # its path (Test-E2eRemotePreflight keeps that rule), so a new path each run would leave it blocked on the
                # LAN and every packet would go by an Iroh relay. Data, tools and the run's logs stay per run.
                run = $remoteRun; bin = Join-Path $mc.binRoot "e2e\bin\i$slot"; data = Join-Path $remoteRun "i$i\data"; tools = Join-Path $remoteRun "i$i\tools"
            }
            if ($grp) { $remote.group = $Group }
            # Several games on one machine (or a group's game): each in its own game copy (matrix.json
            # machines.<m>.instances), its window at its own place on that desktop. The copy is made on the first run
            # (Test-E2eRemotePreflight). A group's slots are its copies and tiles: two groups never share a window place.
            if ($grp -or @($machines | Where-Object { $_ -eq $machines[$i] }).Count -gt 1) {
                if (-not $mc['instances']) { throw "scenario '$Scenario': several games on '$($machines[$i])', whose matrix.json entry has no instances block" }
                $ic = $mc.instances
                $copy = if ($grp) { $slot } else { $k }
                $remote.gameDir = $ic.gameDir.Replace('{n}', "$copy")
                $remote.gameSource = $ic.source
                $t = $ic.tile
                $remote.tile = @((($copy % $t.columns) * $t.width), ([math]::Floor($copy / $t.columns) * $t.height), $t.width, $t.height)
            }
        }
        $dataDir = if ($remote) { $remote.data } else { Join-Path $Run "i$i\data" }
        [ordered]@{
            index = $i
            role = $roles[$i]
            seat = $i
            machine = $machines[$i]
            remote = $remote
            portBase = $portBase
            # roleFlows: a role's own flow names (testpc-4: the host waits for three guests, every guest runs one flow).
            flows = @($(if ($sc['roleFlows'] -and $sc.roleFlows[$roles[$i]]) { $sc.roleFlows[$roles[$i]] } else { $sc.flows }) | ForEach-Object { "$($roles[$i])-$_.flow" })
            env = Get-E2eInstanceEnv $Matrix $sc $c $i $Run $ExtraEnv $dataDir -PortBase $portBase -HubLink $hubLink
        }
    }
    $hub = $null
    if ($sc.transport -eq 'hub') {
        $hubArgs = @('hub', '--link', "$hubLink")
        if ($c['impair']) { $hubArgs += '--impair', [string]$c['impair'], '--seed', "$($c['seed'])" }
        $hub = [ordered]@{ link = $hubLink; args = $hubArgs }
        # The games' machine runs it: from instance 0's package there, its log in the remote run folder, as its own task.
        $r0 = @($instances)[0]['remote']
        if ($r0) {
            $hub.remote = [ordered]@{ machine = $r0.machine; ssh = $r0.ssh; user = $r0.user; run = $r0.run
                exe = Join-Path $r0.bin $script:BridgeExe; log = Join-Path $r0.run 'hub.log'; tools = $r0.tools
                task = $(if ($grp) { "SfxtE2eHub-$Group" } else { 'SfxtE2eHub' }) }
        }
    }
    # The other machines' locks (TestPc.psm1 Enter-E2eMachineLocks): a group's own, or the machine's and every group's.
    $locks = @(foreach ($name in @(@($instances) | Where-Object { $_['remote'] } | ForEach-Object { $_.remote.machine } | Sort-Object -Unique)) {
            $mc = $Matrix.machines[$name]
            if ($grp) { [ordered]@{ machine = $name; group = $Group; lock = $grp.lock; machineLock = $mc.lock } }
            else { [ordered]@{ machine = $name; lock = $mc.lock; groups = @((Get-E2eMachineGroups $mc).Values | ForEach-Object { $_.lock }) } }
        })
    # A cell plays one match unless it says otherwise (cells.<c>.matches), and a scenario keeps the matches it needs in
    # a cell (matchesByCell: the room's rotation); a run of fewer than the scenario's ends its flows at their stop-after
    # step (Get-E2eFlows).
    $matchCount = if ($sc['matchesByCell'] -and $sc.matchesByCell.Contains($Cell)) { $sc.matchesByCell[$Cell] } elseif ($c.Contains('matches')) { $c.matches } else { 1 }
    if ([int]$matchCount -lt 1) { throw "scenario '$Scenario' cell '$Cell': matches must be 1 or more" }
    $battles = [math]::Min([int]$sc.battles, [int]$matchCount)
    $windowed = $null
    if ($sc['windowed']) {
        if (-not $Matrix['windowedConfig']) { throw "scenario '$Scenario' is windowed, and matrix.json has no windowedConfig" }
        $windowed = Join-Path $PSScriptRoot $Matrix.windowedConfig.file
    }
    [ordered]@{
        schema = 1
        run = $Run
        scenario = $Scenario
        cell = $Cell
        milestone = $sc.milestone
        transport = $sc.transport

        battles = $battles
        expectHeld = [bool]$c['expectHeld']
        drop = $sc['drop']

        baselineSeconds = $c['baselineSeconds']
        impair = $impair
        hub = $hub
        windowedConfig = $windowed
        group = $(if ($Group) { $Group } else { $null })
        locks = $locks
        instances = @($instances)
    }
}


# The ${name} variables an instance's env waits for.
function Get-E2eEnvVars([System.Collections.IDictionary]$Values) {
    @($Values.Values | ForEach-Object { [regex]::Matches([string]$_, '\$\{(\w+)\}') } | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique)
}

# KEY=VALUE lines (Launcher.cxx: '#' lines are skipped). $null while a ${name} is not known.
function Format-E2eEnvFile([System.Collections.IDictionary]$Values, [hashtable]$Vars, [string]$Header) {
    $lines = [System.Collections.Generic.List[string]]::new()
    $lines.Add("# $Header")
    foreach ($k in $Values.Keys) {
        $v = [string]$Values[$k]
        if ($null -ne $Vars) {
            foreach ($m in [regex]::Matches($v, '\$\{(\w+)\}')) { if (-not $Vars.ContainsKey($m.Groups[1].Value)) { return $null } }
            $v = [regex]::Replace($v, '\$\{(\w+)\}', { param($m) [string]$Vars[$m.Groups[1].Value] }.GetNewClosure())
        }
        $lines.Add("$k=$v")
    }
    ($lines -join "`r`n") + "`r`n"
}

# --- the run folder ----------------------------------------------------------------------------------------------

function Resolve-E2ePackage([string]$Package, [string]$Root) {
    if ($Package) {
        if (-not (Test-Path -LiteralPath $Package)) { throw "package '$Package' not found" }
        return (Resolve-Path -LiteralPath $Package).Path
    }
    $zip = Get-ChildItem (Join-Path $Root 'dist') -Filter 'sfxt-ember-*.zip' -ErrorAction SilentlyContinue |
        Where-Object Name -NotMatch '-symbols' | Sort-Object LastWriteTime | Select-Object -Last 1
    if (-not $zip) { throw 'no package: run scripts\build.ps1 and scripts\package.ps1, or pass -Package <zip or folder>' }
    return $zip.FullName
}

function Expand-E2ePackage([string]$Package, [string]$Destination) {
    New-Item -ItemType Directory -Force $Destination | Out-Null
    if (Test-Path -LiteralPath $Package -PathType Container) { Copy-Item (Join-Path $Package '*') $Destination -Recurse -Force }
    else { Expand-Archive -LiteralPath $Package -DestinationPath $Destination -Force }
}

function Test-E2ePackage([string]$Bin, [System.Collections.IDictionary]$Plan) {
    $need = @($script:PackageFiles)
    if (@($Plan.instances | Where-Object { $_.env['SFXT_XLIVE'] -ne 'game' })) { $need += 'xlive.dll' }
    $missing = @($need | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Bin $_)) })
    if ($missing) { throw "the package lacks $($missing -join ', ') (testing the package catches packaging mistakes: TEST_PLAN §5.2)" }
}

function Resolve-E2eSaveSeed {
    <#
    The Documents folder every instance starts from (matrix.json saveSeed; NOTICES.md, SAVES.md recipe A): -SaveSeed
    when given, else matrix.json's; 'none' (or no seed anywhere) is $null, a first start. A seed needs the instances'
    own Documents (SFXT_DOCUMENTS=instance) and a save in it (CAPCOM\SFTK\savedata\<xuid>\save.dat).
    #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan, [string]$SaveSeed)
    if ($SaveSeed -eq 'none') { return $null }
    $dir = if ($SaveSeed) { $SaveSeed } elseif ($Matrix['saveSeed']) { [string]$Matrix.saveSeed['dir'] } else { '' }
    if (-not $dir) { return $null }
    $shared = @($Plan.instances | Where-Object { $_.env['SFXT_DOCUMENTS'] -ne 'instance' } | ForEach-Object index)
    if ($shared) { throw "a save seed needs each instance's own Documents (SFXT_DOCUMENTS=instance), which instance $($shared -join ', ') has not" }
    $saves = @(Get-ChildItem -LiteralPath (Join-Path $dir 'CAPCOM\SFTK\savedata') -Directory -ErrorAction SilentlyContinue |
        Where-Object { Test-Path -LiteralPath (Join-Path $_.FullName 'save.dat') })
    if (-not $saves) {
        throw "no save seed in $dir (CAPCOM\SFTK\savedata\<xuid>\save.dat): make one with scripts\e2e\Save-E2eSeed.ps1 from a run with -SaveSeed none, or pass -SaveSeed none"
    }
    (Resolve-Path -LiteralPath $dir).Path
}

# A seed's contents into an instance's Documents folder (<data>\documents, SFXT_DOCUMENTS=instance).
function Copy-E2eSaveSeed([string]$Seed, [string]$Data) {
    $documents = Join-Path $Data 'documents'
    New-Item -ItemType Directory -Force $documents | Out-Null
    Copy-Item (Join-Path $Seed '*') $documents -Recurse -Force
}

# A windowed scenario's config.ini (matrix.json windowedConfig) where the game reads it: <documents>\CAPCOM\SFTK\.
function Copy-E2eWindowedConfig([string]$Config, [string]$Data) {
    $dir = Join-Path $Data 'documents\CAPCOM\SFTK'
    New-Item -ItemType Directory -Force $dir | Out-Null
    Copy-Item -LiteralPath $Config (Join-Path $dir 'config.ini') -Force
}

function New-E2eRunFolder {
    <#
    Creates the run folder: every instance's bin (the package) and data folders, sfxt.env and plan.json. A ${name}
    in an env stays as written until launch. -SaveSeed (Resolve-E2eSaveSeed) is copied into each instance on this PC as
    its Documents folder (<data>\documents; Publish-E2eRemote copies it to the others). -SaveRecipe runs once per
    instance after its folders exist.
    #>
    param(
        [Parameter(Mandatory)][System.Collections.IDictionary]$Plan,
        [Parameter(Mandatory)][string]$Run,
        [Parameter(Mandatory)][string]$Package,
        [string]$SaveSeed,
        [scriptblock]$SaveRecipe
    )
    if (Test-Path -LiteralPath $Run) { throw "the run folder $Run already exists" }
    New-Item -ItemType Directory -Force $Run | Out-Null
    foreach ($inst in $Plan.instances) {
        $bin = Join-Path $Run "i$($inst.index)\bin"
        $data = Join-Path $Run "i$($inst.index)\data"
        Expand-E2ePackage $Package $bin
        Test-E2ePackage $bin $Plan
        New-Item -ItemType Directory -Force $data | Out-Null
        if ($SaveSeed -and -not $inst['remote']) { Copy-E2eSaveSeed -Seed $SaveSeed -Data $data }
        if ($Plan['windowedConfig'] -and -not $inst['remote']) { Copy-E2eWindowedConfig -Config $Plan.windowedConfig -Data $data }
        $text = Format-E2eEnvFile $inst.env $null "written by scripts/e2e/Invoke-E2e.ps1: $($Plan.scenario)/$($Plan.cell) instance $($inst.index)"
        Set-Content -LiteralPath (Join-Path $bin 'sfxt.env') -Value $text -NoNewline -Encoding ascii
        if ($SaveRecipe) { & $SaveRecipe $inst $Plan $Run }
    }
    $Plan | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $Run 'plan.json') -Encoding utf8
}

function Get-E2eRunListing {
    <# The run folder as text (relative paths, sfxt.env contents, the hub command), with the run path as <run>. #>
    param([Parameter(Mandatory)][string]$Run)
    $root = (Resolve-Path -LiteralPath $Run).Path.TrimEnd('\')
    # Ordinal order: the listing is compared with a checked-in file, so it must not depend on the culture.
    $items = [System.Collections.Generic.List[object]]::new()
    $items.AddRange(@(Get-ChildItem -LiteralPath $root -Recurse -Force))
    $items.Sort({ param($a, $b) [string]::CompareOrdinal($a.FullName.ToLowerInvariant(), $b.FullName.ToLowerInvariant()) })
    foreach ($item in $items) {
        $rel = $item.FullName.Substring($root.Length + 1)
        if ($item.PSIsContainer) { "$rel\"; continue }
        $rel
        if ($item.Name -eq 'sfxt.env') {
            foreach ($line in Get-Content -LiteralPath $item.FullName) { '    ' + $line.Replace($root, '<run>') }
        }
    }
    $plan = Get-Content -LiteralPath (Join-Path $root 'plan.json') -Raw | ConvertFrom-Json -AsHashtable
    if ($plan['hub']) {
        $where = if ($plan.hub['remote']) { " (on $($plan.hub.remote.machine): $($plan.hub.remote.exe), log $($plan.hub.remote.log))" } else { '' }
        'hub: ' + (@($script:BridgeExe) + $plan.hub.args -join ' ') + $where
    }
    if ($plan['windowedConfig']) { 'windowed: ' + (Split-Path $plan.windowedConfig -Leaf) + ' as <data>\documents\CAPCOM\SFTK\config.ini' }
    "battles: $($plan.battles)"
    foreach ($l in @($plan['locks'] | Where-Object { $_ })) {
        if ($l['group']) { "locks: $($l.machine) group $($l.group): $($l.lock) (waits while $($l.machineLock) is held without the group locks)" }
        else { "locks: $($l.machine): $(@(@($l.lock) + @($l.groups)) -join ', ')" }
    }
    foreach ($inst in @($plan.instances | Where-Object { $_['remote'] })) {
        $line = "i$($inst.index): on $($inst.remote.machine) ($($inst.remote.ssh)) in $($inst.remote.run)\i$($inst.index), bin $($inst.remote.bin), game $($inst.remote.gameDir), lock $($inst.remote.lock)"
        if ($inst.remote['gameSource']) { $line += ", copy of $($inst.remote.gameSource), window at $($inst.remote.tile -join ',')" }
        if ($inst.remote['group']) { $line += ", group $($inst.remote.group) slot $($inst.remote.slot) (tasks SfxtE2e$($inst.remote.slot), SfxtE2eShot$($inst.remote.slot))" }
        $line
    }
}

# The launcher copies SfxtSidecar.dll to SfxtSidecar.run.dll beside itself at every start (Launcher.cxx), so that copy
# is not a package file; sfxt.env is written at launch.
function Get-E2eFileHashes([string]$Run, [System.Collections.IDictionary]$Plan) {
    foreach ($inst in $Plan.instances) {
        $bin = Join-Path $Run "i$($inst.index)\bin"
        foreach ($f in Get-ChildItem -LiteralPath $bin -Recurse -File | Where-Object Name -NotIn 'sfxt.env', 'SfxtSidecar.run.dll' | Sort-Object FullName) {
            [ordered]@{ instance = $inst.index; path = $f.FullName.Substring($bin.Length + 1); sha256 = (Get-FileHash -LiteralPath $f.FullName).Hash.ToLowerInvariant() }
        }
    }
}

function Write-E2eArtifacts([string]$Run, [System.Collections.IDictionary]$Plan, [string]$Package) {
    $pkgHash = if (Test-Path -LiteralPath $Package -PathType Leaf) { (Get-FileHash -LiteralPath $Package).Hash.ToLowerInvariant() } else { $null }
    # The symbols zip beside a package zip: the PDBs that make this run's crash dumps readable (package CR).
    $symbols = $Package -replace '\.zip$', '-symbols.zip'
    $symHash = if ($symbols -ne $Package -and (Test-Path -LiteralPath $symbols)) { (Get-FileHash -LiteralPath $symbols).Hash.ToLowerInvariant() } else { $null }
    [ordered]@{
        package = $Package; packageSha256 = $pkgHash
        symbols = if ($symHash) { $symbols } else { $null }; symbolsSha256 = $symHash
        files = @(Get-E2eFileHashes $Run $Plan)
    } | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $Run 'artifacts.json') -Encoding utf8
}

# True when no bin file changed since artifacts.json (a build writing into the run, an antivirus quarantine).
function Test-E2eArtifacts([string]$Run, [System.Collections.IDictionary]$Plan) {
    $before = (Get-Content -LiteralPath (Join-Path $Run 'artifacts.json') -Raw | ConvertFrom-Json).files | ForEach-Object { "$($_.instance)|$($_.path)|$($_.sha256)" }
    $now = Get-E2eFileHashes $Run $Plan | ForEach-Object { "$($_.instance)|$($_.path)|$($_.sha256)" }
    -not (Compare-Object @($before) @($now))
}

function Write-E2eProvenance([string]$Run, [System.Collections.IDictionary]$Plan, [string]$Root, [string]$GameDir, [string]$Package) {
    $git = { param([string[]]$a) $o = & git -C $Root @a 2>$null; if ($LASTEXITCODE) { $null } else { $o } }
    $diff = (& $git @('diff', 'HEAD', '--binary')) -join "`n"
    $status = (& $git @('status', '--porcelain')) -join "`n"
    $commit = & $git @('rev-parse', 'HEAD')
    $sha = [System.Security.Cryptography.SHA256]::Create()
    $fingerprint = -join ($sha.ComputeHash([System.Text.Encoding]::UTF8.GetBytes("$commit`n$status`n$diff")) | ForEach-Object { $_.ToString('x2') })
    $exe = Join-Path $GameDir $script:GameExe
    [ordered]@{
        scenario = $Plan.scenario; cell = $Plan.cell
        branch = & $git @('rev-parse', '--abbrev-ref', 'HEAD'); commit = $commit; dirty = [bool]$status
        sourceFingerprint = $fingerprint
        package = $Package
        gameDir = $GameDir
        gameSha256 = if (Test-Path -LiteralPath $exe) { (Get-FileHash -LiteralPath $exe).Hash.ToLowerInvariant() } else { $null }
        # U20: whether the Community build needs Steam running is still open; every run records it.
        steamRunning = [bool](Get-Process steam -ErrorAction SilentlyContinue)
        machine = $env:COMPUTERNAME; user = $env:USERNAME
        started = (Get-Date).ToString('o')
    } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $Run 'provenance.json') -Encoding utf8
}

# --- preflight ---------------------------------------------------------------------------------------------------

function Test-E2ePreflight {
    <# Fails fast before anything starts: the game build, a game already running, busy ports. #>
    param([Parameter(Mandatory)][hashtable]$Matrix, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan, [Parameter(Mandatory)][string]$GameDir)
    $problems = [System.Collections.Generic.List[string]]::new()
    # Only for a game on this PC: a run whose games are all on another machine neither needs this PC's install nor minds
    # the owner's own game here (TestPc.psm1 checks that machine).
    if (@($Plan.instances | Where-Object { -not $_['remote'] })) {
        $exe = Join-Path $GameDir $script:GameExe
        if (-not (Test-Path -LiteralPath $exe)) { $problems.Add("$exe not found") }
        else {
            $sha = (Get-FileHash -LiteralPath $exe).Hash.ToLowerInvariant()
            if ($sha -ne $Matrix.game.sha256) { $problems.Add("$exe is sha256 $sha, not $($Matrix.game.build) ($($Matrix.game.sha256))") }
        }
        # Another SFTK would hold the room's ports and the single-instance check, and is not the harness's to stop.
        $running = @(Get-Process -Name ([IO.Path]::GetFileNameWithoutExtension($script:GameExe)) -ErrorAction SilentlyContinue)
        if ($running) { $problems.Add("SFTK is already running (pid $($running.Id -join ', ')): close it first") }
    }
    $ports = @($Plan.instances | Where-Object { -not $_['remote'] } | ForEach-Object { $b = $_.portBase; $b..($b + $script:PortSpan - 1) })
    if ($Plan.hub -and -not $Plan.hub['remote']) { $ports += $Plan.hub.link }
    $busy = @(Get-NetTCPConnection -State Listen -ErrorAction SilentlyContinue | Where-Object { $_.LocalPort -in $ports } | ForEach-Object LocalPort | Sort-Object -Unique)
    $busy += @(Get-NetUDPEndpoint -ErrorAction SilentlyContinue | Where-Object { $_.LocalPort -in $ports } | ForEach-Object LocalPort | Sort-Object -Unique)
    if ($busy) { $problems.Add("ports in use: $(($busy | Sort-Object -Unique) -join ', ')") }
    if ($problems.Count) { throw "preflight failed:`n  " + ($problems -join "`n  ") }
}

# The game needs a D3D9 device in an interactive desktop. A runner service (session 0) starts the instances through a
# scheduled task in the logged-on user's session instead; $null when nobody is logged on (the run is skipped).
function Get-E2eStartMode {
    if ([System.Diagnostics.Process]::GetCurrentProcess().SessionId -ne 0) { return 'direct' }
    $user = (Get-CimInstance Win32_ComputerSystem).UserName
    if ($user) { return 'task' }
    return $null
}

# --- processes ---------------------------------------------------------------------------------------------------

# A process the harness started. Stop only matches the same pid AND start time, so a reused pid is never killed.
class E2eProcess {
    [int]$Id
    [datetime]$StartTime
    [System.Diagnostics.Process]$Handle

    static [E2eProcess] FromId([int]$id) {
        $p = Get-Process -Id $id -ErrorAction SilentlyContinue
        if (-not $p) { return $null }
        # Opening the handle now keeps the exit code readable after the process is gone.
        try { [void]$p.Handle } catch { }
        return [E2eProcess]@{ Id = $id; StartTime = $p.StartTime; Handle = $p }
    }
    [bool] Running() {
        $p = Get-Process -Id $this.Id -ErrorAction SilentlyContinue
        return $p -and $p.StartTime -eq $this.StartTime
    }
    [void] Stop() { if ($this.Running()) { Stop-Process -Id $this.Id -Force -ErrorAction SilentlyContinue } }
    [string] ExitCode() {
        try {
            if (-not $this.Handle -or -not $this.Handle.HasExited) { return '' }
            return '0x{0:x8}' -f $this.Handle.ExitCode
        } catch { return '' }   # no access to the handle: the exit code is unknown, not a failure
    }
}

class E2eHub {
    [System.Diagnostics.Process]$Shell     # cmd.exe holding the redirections; its stdin is the hub's
    [E2eProcess]$Bridge
}

function Start-E2eHub {
    <#
    Starts `sfxt-bridge hub` with stdout to <run>\hub.log. It runs under cmd.exe so the log is a plain file the flows
    can read while the harness keeps the hub's stdin open: closing it is how the hub is told to leave (I5) and print
    STATS.
    #>
    param([Parameter(Mandatory)][string]$Run, [Parameter(Mandatory)][System.Collections.IDictionary]$Plan)
    $exe = Join-Path $Run "i0\bin\$script:BridgeExe"
    $quoted = @($Plan.hub.args | ForEach-Object { if ($_ -match '[\s;&|<>^"]') { '"' + $_ + '"' } else { $_ } }) -join ' '
    $psi = [System.Diagnostics.ProcessStartInfo]::new($env:ComSpec, "/d /s /c `"`"$exe`" $quoted 1>`"$Run\hub.log`" 2>&1`"")
    $psi.UseShellExecute = $false
    $psi.RedirectStandardInput = $true
    $psi.CreateNoWindow = $true
    $psi.WorkingDirectory = $Run
    $shell = [System.Diagnostics.Process]::Start($psi)
    $bridge = $null
    $deadline = [DateTime]::UtcNow.AddSeconds(10)
    while (-not $bridge -and [DateTime]::UtcNow -lt $deadline) {
        $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($shell.Id) AND Name='$script:BridgeExe'" | Select-Object -First 1
        if ($child) { $bridge = [E2eProcess]::FromId($child.ProcessId) } else { Start-Sleep -Milliseconds 100 }
    }
    if (-not $bridge) { throw "the hub did not start (see $Run\hub.log)" }
    [E2eHub]@{ Shell = $shell; Bridge = $bridge }
}

function Stop-E2eHub([E2eHub]$Hub) {
    if (-not $Hub) { return }
    try { $Hub.Shell.StandardInput.Close() } catch { }
    if (-not $Hub.Shell.WaitForExit($script:HubExitMs)) { $Hub.Bridge.Stop(); $Hub.Shell.Kill() }
}

# One instance's processes.
class E2eInstanceRun {
    [int]$Index
    [string]$Bin
    [string]$Data
    [E2eProcess]$Launcher
    [E2eProcess]$Game
    [bool]$Dropped
    [int]$DropXliveMark = -1                # xlive.log lines when another instance was dropped
    [bool]$Tiled
    [int]$Shots
    [hashtable]$BattleStartMs = @{}
    [hashtable]$BattleSeconds = @{}
}

# Reads what a log gained since the last call: complete lines only, decoding UTF-8 across reads.
class E2eLogReader {
    [string]$Path
    [long]$Position
    [string]$Tail = ''
    [System.Text.Decoder]$Decoder = [System.Text.Encoding]::UTF8.GetDecoder()

    E2eLogReader([string]$path) { $this.Path = $path }

    [string[]] ReadNew() {
        if (-not [System.IO.File]::Exists($this.Path)) { return @() }
        $share = [System.IO.FileShare]::ReadWrite -bor [System.IO.FileShare]::Delete
        $fs = [System.IO.FileStream]::new($this.Path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, $share)
        try {
            if ($fs.Length -lt $this.Position) { $this.Position = 0; $this.Tail = ''; $this.Decoder.Reset() }   # rewritten
            if ($fs.Length -eq $this.Position) { return @() }
            [void]$fs.Seek($this.Position, [System.IO.SeekOrigin]::Begin)
            $bytes = [byte[]]::new($fs.Length - $this.Position)
            $n = $fs.Read($bytes, 0, $bytes.Length)
            $this.Position += $n
            $chars = [char[]]::new($this.Decoder.GetCharCount($bytes, 0, $n))
            [void]$this.Decoder.GetChars($bytes, 0, $n, $chars, 0)
            $parts = ($this.Tail + [string]::new($chars)) -split "`n"
            $this.Tail = $parts[-1]
            if ($parts.Count -eq 1) { return @() }
            return @($parts[0..($parts.Count - 2)] | ForEach-Object { $_.TrimEnd("`r") })
        } finally { $fs.Dispose() }
    }
}

# The flows' window on the real instances (Flow.psm1's E2eFlowIo).
class E2eLiveIo : E2eFlowIo {
    [string]$Run
    [System.Collections.IDictionary]$Plan
    [string]$GameDir
    [string]$StartMode                      # direct or task (Get-E2eStartMode)
    [E2eInstanceRun[]]$Instances
    [hashtable]$Readers = @{}
    [System.Diagnostics.Stopwatch]$Clock = [System.Diagnostics.Stopwatch]::StartNew()

    E2eLiveIo([string]$run, [System.Collections.IDictionary]$plan, [string]$gameDir, [string]$startMode) {
        $this.Run = $run; $this.Plan = $plan; $this.GameDir = $gameDir; $this.StartMode = $startMode
        $this.Instances = @(foreach ($p in $plan.instances) {
                [E2eInstanceRun]@{ Index = $p.index; Bin = Join-Path $run "i$($p.index)\bin"; Data = Join-Path $run "i$($p.index)\data" }
            })
    }

    [string] LogPath([int]$i, [string]$log) {
        $data = $this.Instances[$i].Data
        switch ($log) {
            'sidecar' { return Join-Path $data 'sfxt.log' }
            'xlive' { return Join-Path $data 'xlive.log' }
            'launcher' { return Join-Path $data 'sfxt-launcher.log' }
            'bridge' { return Join-Path $data 'bridge.log' }
            'hub' { return Join-Path $this.Run 'hub.log' }
        }
        throw "unknown log $log"
    }

    [string[]] ReadNewLines([int]$i, [string]$log) {
        $key = "$i/$log"
        if (-not $this.Readers.ContainsKey($key)) { $this.Readers[$key] = [E2eLogReader]::new($this.LogPath($i, $log)) }
        $lines = $this.Readers[$key].ReadNew()
        if ($log -eq 'sidecar') { $this.StampBattles($this.Instances[$i], $lines) }
        return $lines
    }

    # Wall time per battle for the verdict's completion bound, from when the harness saw its start and over lines.
    [void] StampBattles([E2eInstanceRun]$inst, [string[]]$lines) {
        foreach ($l in $lines) {
            if ($l -match '^e2e: battle (\d+) start:') { $inst.BattleStartMs[$Matches[1]] = $this.Clock.ElapsedMilliseconds }
            elseif ($l -match '^e2e: battle (\d+) over:' -and $inst.BattleStartMs.ContainsKey($Matches[1])) {
                $inst.BattleSeconds[$Matches[1]] = ($this.Clock.ElapsedMilliseconds - $inst.BattleStartMs[$Matches[1]]) / 1000.0
            }
        }
    }

    [string] PressPath([int]$i) { return Join-Path $this.Instances[$i].Data 'press.txt' }
    [bool] PressPending([int]$i) { return [System.IO.File]::Exists($this.PressPath($i)) }
    [void] WritePress([int]$i, [string]$mask) {
        # Written whole, then renamed: the sidecar never reads half a file.
        $tmp = $this.PressPath($i) + '.tmp'
        [System.IO.File]::WriteAllText($tmp, $mask)
        [System.IO.File]::Move($tmp, $this.PressPath($i), $true)
    }

    [bool] Launch([int]$i, [hashtable]$vars) {
        $inst = $this.Instances[$i]
        $p = $this.Plan.instances[$i]
        $text = Format-E2eEnvFile $p.env $vars "written by scripts/e2e/Invoke-E2e.ps1: $($this.Plan.scenario)/$($this.Plan.cell) instance $i"
        if ($null -eq $text) { return $false }
        [System.IO.File]::WriteAllText((Join-Path $inst.Bin 'sfxt.env'), $text)
        $launcher = Join-Path $inst.Bin $script:LauncherExe
        if ($this.StartMode -eq 'task') { $inst.Launcher = Start-E2eViaTask $i $inst.Bin $launcher $this.GameDir }
        else {
            $proc = Start-Process -FilePath $launcher -ArgumentList '--game', "`"$($this.GameDir)`"" -WorkingDirectory $inst.Bin -PassThru
            $inst.Launcher = [E2eProcess]@{ Id = $proc.Id; StartTime = $proc.StartTime; Handle = $proc }
        }
        return $true
    }

    # The launcher starts SFTK as its child and waits for it (Launcher.cxx), so the child is this instance's game.
    [void] FindGame([E2eInstanceRun]$inst) {
        if ($inst.Game -or -not $inst.Launcher) { return }
        $child = Get-CimInstance Win32_Process -Filter "ParentProcessId=$($inst.Launcher.Id) AND Name='$script:GameExe'" | Select-Object -First 1
        if ($child) { $inst.Game = [E2eProcess]::FromId($child.ProcessId) }
    }

    [bool] Alive([int]$i) {
        $inst = $this.Instances[$i]
        $this.FindGame($inst)
        if ($inst.Game -and -not $inst.Tiled -and (Get-GameWindow -ProcessId $inst.Game.Id) -ne [IntPtr]::Zero) {
            $this.TileWindows()
            $inst.Tiled = $true
        }
        if ($inst.Game) { return $inst.Game.Running() }
        return $inst.Launcher -and $inst.Launcher.Running()
    }

    [void] TileWindows() {
        $ids = @($this.Instances | ForEach-Object { if ($_.Game) { $_.Game.Id } else { 0 } })
        Set-GameWindowTiles -ProcessIds $ids
    }

    [void] Kill([int]$i) {
        $inst = $this.Instances[$i]
        $this.FindGame($inst)
        $this.MarkDrop($i)
        $inst.Dropped = $true
        if ($inst.Game) { $inst.Game.Stop() }
        if ($inst.Launcher) { $inst.Launcher.Stop() }
    }

    # The others' xlive.log length when instance i is dropped: the verdict looks for their return to the lobby after it.
    [void] MarkDrop([int]$i) {
        foreach ($other in $this.Instances) {
            if ($other.Index -eq $i) { continue }
            $path = $this.LogPath($other.Index, 'xlive')
            $other.DropXliveMark = if (Test-Path -LiteralPath $path) { @(Get-Content -LiteralPath $path).Count } else { 0 }
        }
    }

    [string] Shot([int]$i, [string]$name) {
        $this.ShotHow = ''
        $inst = $this.Instances[$i]
        $this.FindGame($inst)
        if (-not $inst.Game) { return $null }
        $inst.Shots++
        $path = Join-Path $inst.Data ('shots\{0:d2}-{1}.png' -f $inst.Shots, $name)
        $how = Save-GameShot -ProcessId $inst.Game.Id -Path $path
        if (-not $how) { return $null }
        if ($how -like '*-blank') { $this.Report("instance $i`: $(Split-Path $path -Leaf) is all black ($how)") }
        $this.ShotHow = $how
        return $path
    }

    # Before the games are stopped: every running game's bridge is asked to leave (Stop-E2eBridge.ps1), so it prints its
    # I5 STATS line while the sidecar still tees it to bridge.log, where the verdict reads it. A game killed with its
    # bridge up takes the bridge down at once (the sidecar's kill-on-close job): no STATS. All bridges are asked first
    # and waited for after, so no game is stopped while another's bridge still talks to it. A dropped instance is not
    # asked: its drop stands for a crash.
    [void] StopBridges() { $this.FinishBridgeStops($this.StartBridgeStops()) }

    [object[]] StartBridgeStops() {
        $started = foreach ($inst in $this.Instances) {
            if ($inst.Dropped -or -not $inst.Game -or -not $inst.Game.Running()) { continue }
            $log = Join-Path $inst.Data 'bridge-stop.log'
            Remove-Item -LiteralPath $log -Force -ErrorAction SilentlyContinue
            if ($this.StartMode -eq 'task') {
                # A runner service is in session 0, the game in the user's: a console is attached only within a session.
                $user = (Get-CimInstance Win32_ComputerSystem).UserName
                $text = Get-E2eBridgeStopScript -Index $inst.Index -Helper $script:StopBridgeScript -GamePid $inst.Game.Id -Data $inst.Data -User $user
                # Run here and waited for at once: a session-0 runner asks its games one after the other.
                @{ Index = $inst.Index; Lines = @(& ([scriptblock]::Create($text))) }
                continue
            }
            $psi = [System.Diagnostics.ProcessStartInfo]::new('pwsh')
            foreach ($a in '-NoProfile', '-NonInteractive', '-ExecutionPolicy', 'Bypass', '-File', $script:StopBridgeScript,
                '-GamePid', "$($inst.Game.Id)", '-BridgeLog', (Join-Path $inst.Data 'bridge.log'), '-Log', $log) { $psi.ArgumentList.Add($a) }
            # Its own (hidden) console, which it leaves for the bridge's: never the harness's.
            $psi.UseShellExecute = $false
            $psi.CreateNoWindow = $true
            $psi.RedirectStandardOutput = $true
            $psi.RedirectStandardError = $true
            $p = [System.Diagnostics.Process]::Start($psi)
            @{ Index = $inst.Index; Process = $p; Out = $p.StandardOutput.ReadToEndAsync(); Err = $p.StandardError.ReadToEndAsync() }
        }
        return @($started)
    }

    [void] FinishBridgeStops([object[]]$started) {
        foreach ($s in $started) {
            $lines = if ($s.ContainsKey('Lines')) { $s.Lines } else {
                if (-not $s.Process.WaitForExit($script:BridgeStopMs)) { try { $s.Process.Kill() } catch { } }
                @(($s.Out.Result + $s.Err.Result) -split "`r?`n" | Where-Object { $_ })
            }
            foreach ($l in $lines) { $this.Report("instance $($s.Index): $l") }
        }
    }

    [long] NowMs() { return $this.Clock.ElapsedMilliseconds }
    [void] Sleep([int]$ms) { Start-Sleep -Milliseconds $ms }
    [void] Report([string]$line) { Write-Host $line }
}

function Get-E2eBridgeStopScript {
    <#
    The script that runs Stop-E2eBridge.ps1 in the user's desktop session, where the game and its bridge are: as a
    scheduled task under a headless conhost (no window over the game), logging to <data>\bridge-stop.log. It waits
    for the helper's last line and prints the log. Run over ssh on the test PC, or here by a runner in session 0.
    #>
    param([int]$Index, [string]$Helper, [int]$GamePid, [string]$Data, [string]$User)
    $q = { param($s) "'" + $s.Replace("'", "''") + "'" }
    $log = Join-Path $Data 'bridge-stop.log'
    $helperArgs = "--headless pwsh.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File `"$Helper`" -GamePid $GamePid " +
        "-BridgeLog `"$(Join-Path $Data 'bridge.log')`" -Log `"$log`""
    @"
`$log = $(& $q $log)
Remove-Item -LiteralPath `$log -Force -ErrorAction SilentlyContinue
`$principal = New-ScheduledTaskPrincipal -UserId $(& $q $User) -LogonType Interactive
`$action = New-ScheduledTaskAction -Execute 'conhost.exe' -Argument $(& $q $helperArgs)
Register-ScheduledTask -TaskName 'SfxtE2eStop$Index' -Action `$action -Principal `$principal -Force | Out-Null
Start-ScheduledTask -TaskName 'SfxtE2eStop$Index'
`$until = (Get-Date).AddMilliseconds($($script:BridgeStopMs))
while ((Get-Date) -lt `$until -and -not ((Get-Content -LiteralPath `$log -ErrorAction SilentlyContinue) -like 'done exit *')) { Start-Sleep -Milliseconds 200 }
if (Test-Path -LiteralPath `$log) { Get-Content -LiteralPath `$log } else { 'the bridge stop task wrote no log' }
Unregister-ScheduledTask -TaskName 'SfxtE2eStop$Index' -Confirm:`$false -ErrorAction SilentlyContinue
"@
}

function Start-E2eViaTask([int]$Index, [string]$Bin, [string]$Launcher, [string]$GameDir) {
    $cmd = Join-Path $Bin 'run.cmd'
    Set-Content -LiteralPath $cmd -Encoding ascii -Value "@cd /d `"$Bin`"`r`n@start `"`" `"$Launcher`" --game `"$GameDir`""
    $name = "SfxtE2e$Index"
    $user = (Get-CimInstance Win32_ComputerSystem).UserName
    $action = New-ScheduledTaskAction -Execute $cmd
    $principal = New-ScheduledTaskPrincipal -UserId $user -LogonType Interactive
    Register-ScheduledTask -TaskName $name -Action $action -Principal $principal -Force | Out-Null
    Start-ScheduledTask -TaskName $name
    $deadline = [DateTime]::UtcNow.AddSeconds(15)
    while ([DateTime]::UtcNow -lt $deadline) {
        $p = Get-CimInstance Win32_Process -Filter "Name='$script:LauncherExe'" | Where-Object ExecutablePath -EQ $Launcher | Select-Object -First 1
        if ($p) { return [E2eProcess]::FromId($p.ProcessId) }
        Start-Sleep -Milliseconds 200
    }
    throw "instance $Index did not start through the scheduled task $name"
}

function Unregister-E2eTasks([System.Collections.IDictionary]$Plan) {
    foreach ($inst in $Plan.instances) { Unregister-ScheduledTask -TaskName "SfxtE2e$($inst.index)" -Confirm:$false -ErrorAction SilentlyContinue }
}

# Crash dumps of one instance: under its data folder (the reports' database once SFXT_DATA_DIR holds it) and the ones
# Windows Error Reporting keeps per process when LocalDumps is set up.
function Get-E2eDumps([E2eInstanceRun]$Inst) {
    $found = @(Get-ChildItem -LiteralPath $Inst.Data -Recurse -Filter *.dmp -ErrorAction SilentlyContinue)
    $wer = Join-Path $env:LOCALAPPDATA 'CrashDumps'
    foreach ($p in $Inst.Game, $Inst.Launcher) {
        if ($p) { $found += @(Get-ChildItem -LiteralPath $wer -Filter "*.$($p.Id).dmp" -ErrorAction SilentlyContinue | Where-Object LastWriteTime -GE $p.StartTime) }
    }
    $found
}

function Complete-E2eRun {
    <#
    Ends a run: notes which instances died on their own, stops what the harness started (unless -KeepRunning), copies
    dumps into i<n>\dumps, re-checks the artifacts and writes results.json.
    #>
    param(
        [Parameter(Mandatory)][E2eLiveIo]$Io,
        [E2eHub]$Hub,
        [Parameter(Mandatory)][hashtable]$FlowResult,
        [switch]$KeepRunning
    )
    $instances = foreach ($inst in $Io.Instances) {
        # A remote instance's Alive is an ssh round trip that can fail; results.json must still be written, so the
        # remote cleanup (Complete-E2eRemote, which re-checks it) runs. A local Alive does not throw.
        $alive = try { $Io.Alive($inst.Index) } catch { Write-Host "instance $($inst.Index): $($_.Exception.Message)"; $false }
        $exitedEarly = $inst.Launcher -and -not $alive -and -not $inst.Dropped
        $exit = if ($inst.Game) { $inst.Game.ExitCode() } else { '' }
        if (-not $exit -and $inst.Launcher) { $exit = $inst.Launcher.ExitCode() }
        [ordered]@{
            index = $inst.Index
            launcherPid = if ($inst.Launcher) { $inst.Launcher.Id } else { $null }
            gamePid = if ($inst.Game) { $inst.Game.Id } else { $null }
            exitedEarly = [bool]$exitedEarly
            exitDetail = if ($exitedEarly -and $exit) { "(exit $exit)" } else { '' }
            dropped = $inst.Dropped
            dropXliveMark = $inst.DropXliveMark
            battleSeconds = $inst.BattleSeconds
        }
    }
    if (-not $KeepRunning) {
        $Io.StopBridges()
        foreach ($inst in $Io.Instances) {
            if ($inst.Game) { $inst.Game.Stop() }
            if ($inst.Launcher) { $inst.Launcher.Stop() }
        }
        Stop-E2eHub $Hub
        if ($Io.StartMode -eq 'task') { Unregister-E2eTasks $Io.Plan }
    }
    foreach ($r in $instances) {
        $inst = $Io.Instances[$r.index]
        $dumps = @(Get-E2eDumps $inst)
        if ($dumps) {
            $dest = Join-Path $Io.Run "i$($inst.Index)\dumps"
            New-Item -ItemType Directory -Force $dest | Out-Null
            foreach ($d in $dumps) { if (-not $d.FullName.StartsWith($inst.Data)) { Copy-Item -LiteralPath $d.FullName $dest } }
        }
        $r.dumps = @($dumps | ForEach-Object Name)
    }
    $results = [ordered]@{
        scenario = $Io.Plan.scenario; cell = $Io.Plan.cell
        flowsPassed = $FlowResult.passed; failure = $FlowResult.failure
        artifactsUnchanged = Test-E2eArtifacts $Io.Run $Io.Plan
        vars = $FlowResult.vars
        instances = @($instances)
        steps = @($FlowResult.results | ForEach-Object { [ordered]@{ instance = $_.Instance; step = $_.Step; status = $_.Status; ms = $_.Ms; detail = $_.Detail } })
        ended = (Get-Date).ToString('o')
    }
    $results | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath (Join-Path $Io.Run 'results.json') -Encoding utf8
    $results
}

# The steps each instance runs: the matrix's preflight waits and guards, then its flow files in order, up to their
# stop-after step for the plan's battles when the cell plays fewer than the scenario (matrix.json cells.<c>.matches).
function Get-E2eFlows([hashtable]$Matrix, [System.Collections.IDictionary]$Plan, [string]$FlowDir) {
    $preflight = ConvertFrom-E2eFlow -Text ($Matrix.preflight -join "`n") -Source 'matrix.json preflight'
    $full = [int]$Plan.battles -ge [int]$Matrix.scenarios[$Plan.scenario].battles
    , @(foreach ($inst in $Plan.instances) {
            $steps = [System.Collections.Generic.List[E2eStep]]::new()
            $steps.AddRange([E2eStep[]]$preflight)
            foreach ($f in $inst.flows) {
                $path = Join-Path $FlowDir $f
                if (-not (Test-Path -LiteralPath $path)) { throw "flow $path not found (flows come with M1/M2/M3)" }
                $steps.AddRange([E2eStep[]](Read-E2eFlowFile $path))
            }
            , (Select-E2eFlowSteps -Steps $steps.ToArray() -Battles $Plan.battles -Full:$full -Source ($inst.flows -join ', '))
        })
}

Export-ModuleMember -Function Read-E2eMatrix, Get-E2ePortBase, Get-E2eInstanceEnv, Get-E2eMachineGroups, Resolve-E2ePlan, Get-E2eEnvVars,
    Format-E2eEnvFile, Resolve-E2ePackage, Resolve-E2eSaveSeed, Copy-E2eSaveSeed, Copy-E2eWindowedConfig, New-E2eRunFolder, Get-E2eRunListing, Write-E2eArtifacts, Write-E2eProvenance,
    Test-E2ePreflight, Get-E2eStartMode, Start-E2eHub, Stop-E2eHub, Complete-E2eRun, Get-E2eFlows, Get-E2eBridgeStopScript
