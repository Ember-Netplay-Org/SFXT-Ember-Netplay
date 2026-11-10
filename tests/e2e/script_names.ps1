#Requires -Version 7.2
# Run by harness_test.ps1 in a child pwsh: loads only a script's `using module` lines, then checks that every command
# it calls by name and every type it names resolves. A function or class the script uses from a module it forgot to
# load (F-M1H-1: Invoke-E2e.ps1 without TestPc.psm1) shows up here, without running the script. Prints one
# 'unresolved <kind> <name>' line per miss; exit 1 when there is one.
param([Parameter(Mandatory)][string]$Script)
$ErrorActionPreference = 'Stop'
$Script = (Resolve-Path -LiteralPath $Script).Path
$tokens = $errors = $null
$ast = [System.Management.Automation.Language.Parser]::ParseFile($Script, [ref]$tokens, [ref]$errors)
if ($errors) { Write-Output "parse error: $($errors[0].Message)"; exit 1 }

# The script's own `using module` lines, with paths made absolute, then the checks: one script block, so the modules'
# classes are in scope where the types are looked up.
$dir = Split-Path -Parent $Script
$using = foreach ($u in $ast.UsingStatements) {
    if ($u.UsingStatementKind -ne 'Module') { continue }
    $name = $u.Name.Value
    if (-not [IO.Path]::IsPathRooted($name)) { $name = Join-Path $dir $name }
    "using module '$($name.Replace("'", "''"))'"
}
$own = @($ast.FindAll({ $args[0] -is [System.Management.Automation.Language.FunctionDefinitionAst] }, $true) | ForEach-Object Name)
$commands = @($ast.FindAll({ $args[0] -is [System.Management.Automation.Language.CommandAst] }, $true) |
        ForEach-Object { $_.GetCommandName() } | Where-Object { $_ -and $_ -notin $own } | Sort-Object -Unique)
$types = @($ast.FindAll({
            $args[0] -is [System.Management.Automation.Language.TypeExpressionAst] -or
            $args[0] -is [System.Management.Automation.Language.TypeConstraintAst]
        }, $true) | ForEach-Object { $_.TypeName.FullName } | Sort-Object -Unique)

$check = @"
$($using -join "`n")
`$missing = @()
foreach (`$c in @($(($commands | ForEach-Object { "'$($_.Replace("'", "''"))'" }) -join ', '))) {
    if (-not (Get-Command -Name `$c -ErrorAction SilentlyContinue)) { `$missing += "unresolved command `$c" }
}
$(($types | ForEach-Object { "try { [void][$_] } catch { `$missing += 'unresolved type $($_.Replace("'", "''"))' }" }) -join "`n")
`$missing
"@
$file = Join-Path ([IO.Path]::GetTempPath()) "sfxt-names-$PID.ps1"
try {
    Set-Content -LiteralPath $file -Value $check -Encoding utf8
    $missing = @(& $file)
} finally {
    Remove-Item -LiteralPath $file -Force -ErrorAction SilentlyContinue
}
$missing
Write-Output "checked $($commands.Count) commands, $($types.Count) types"
if ($missing) { exit 1 }
exit 0
