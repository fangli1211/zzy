<#
.SYNOPSIS
  Run any command in a correctly configured Cygwin + Madagascar (RSF) shell.

.DESCRIPTION
  Fixes the "cannot open shared object file: libdrsf.dll" / hanging sf*.exe
  problem. Cygwin resolves DLLs through PATH, but its BLAS/LAPACK runtime
  (cygblas-0.dll) lives in lib/lapack, which the stock env.sh did not add.
  This script sets a PROCESS-LOCAL PATH (no global/user PATH changes) and
  sources the patched env.sh before running the command.

.EXAMPLE
  .\run-madagascar.ps1 -Command "sfspike n1=5 n2=3 | sfattr"

.EXAMPLE
  .\run-madagascar.ps1 -WorkDir E:\fwi_demo -Command "scons -f SConstruct.real"

.EXAMPLE
  .\run-madagascar.ps1
  (opens an interactive Madagascar shell)
#>
param(
    [string]$Command = '',
    [string]$WorkDir = ''
)

$ErrorActionPreference = 'Stop'
$cyg = 'E:\cygwin64'
$cygBin = Join-Path $cyg 'bin'
$rsfBin = Join-Path $cyg 'opt\madagascar\bin'
$lapack = Join-Path $cyg 'lib\lapack'

# Process-local PATH only. Never touch the global/user PATH: mixing Cygwin bin
# into the global PATH is what caused the earlier DLL confusion.
$env:PATH = "$cygBin;$rsfBin;$lapack;$env:PATH"
$env:RSFROOT = '/opt/madagascar'

if (-not $WorkDir) { $WorkDir = (Get-Location).Path }
$cygpath = Join-Path $cygBin 'cygpath.exe'
$cygWork = (& $cygpath -u $WorkDir).Trim()

$tmpSh = Join-Path (Join-Path $cyg 'tmp') ("mad_run_{0}.sh" -f $PID)
if ($Command) {
    $lines = @(
        '. /opt/madagascar/share/madagascar/etc/env.sh',
        "cd $cygWork",
        $Command
    )
} else {
    $lines = @(
        '. /opt/madagascar/share/madagascar/etc/env.sh',
        "cd $cygWork",
        'echo Madagascar Cygwin shell ready. Type exit to leave.',
        'exec bash -i'
    )
}

# Write LF-only, UTF-8 without BOM (PowerShell 5.1 default is UTF-16 / BOM,
# which Cygwin sh cannot parse).
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($tmpSh, (($lines -join "`n") + "`n"), $utf8NoBom)
$cygSh = (& $cygpath -u $tmpSh).Trim()

try {
    & (Join-Path $cygBin 'bash.exe') --noprofile --norc $cygSh
    $rc = $LASTEXITCODE
} finally {
    Remove-Item -LiteralPath $tmpSh -Force -ErrorAction SilentlyContinue
}
exit $rc
