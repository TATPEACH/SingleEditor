[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$DocumentTests,
    [string]$FFmpeg = 'ffmpeg'
)
$ErrorActionPreference = 'Stop'
$tests = (Resolve-Path -LiteralPath $DocumentTests).Path
$encoder = (Get-Command $FFmpeg -CommandType Application -ErrorAction Stop).Source
$outPath = Join-Path (Split-Path $PSScriptRoot) 'out'
if (!(Test-Path -LiteralPath $outPath)) { $null = New-Item -ItemType Directory -Path $outPath }
$out = Get-Item -LiteralPath $outPath
# Save pins physical parent directories. Some long-lived worktrees link out to a workspace archive.
$physicalOut = if ($out.LinkType -eq 'Junction') { $out.Target | Select-Object -First 1 } else { $out.FullName }
$root = Join-Path $physicalOut 'audio-fixtures/import-suite'
$null = New-Item -ItemType Directory -Path $root -Force
$oldCache = $env:SINGLE_EDITOR_MEDIA_CACHE_DIR
$oldTemp = $env:TEMP
$oldTmp = $env:TMP
function Convert-Fixture([string[]]$Options) {
    & $encoder -nostdin -hide_banner -loglevel error -y @Options
    if ($LASTEXITCODE) { throw "FFmpeg fixture generation failed ($LASTEXITCODE)" }
}
Push-Location -LiteralPath $root
try {
    $env:SINGLE_EDITOR_MEDIA_CACHE_DIR = Join-Path $root 'cache'
    $env:TEMP = (New-Item -ItemType Directory -Path (Join-Path $root 'scratch') -Force).FullName
    $env:TMP = $env:TEMP
    Convert-Fixture @('-f','lavfi','-i','aevalsrc=0.41*sin(2*PI*613*t)|0.27*sin(2*PI*997*t):s=48000:d=0.45','-c:a','pcm_s24le','source.wav')
    Convert-Fixture @('-i','source.wav','-c:a','aac','-b:a','160k','aac.m4a')
    Convert-Fixture @('-i','source.wav','-c:a','alac','alac.m4a')
    Convert-Fixture @('-i','source.wav','-c:a','libopus','voice.opus')
    Convert-Fixture @('-i','source.wav','-c:a','pcm_s16le','-f','aiff','sowt.aifc')
    foreach ($file in 'aac.m4a','alac.m4a','voice.opus','sowt.aifc') {
        $reference = "$file-reference.wav"
        # Independent decoder, limited to the original sample duration for the AAC end padding.
        Convert-Fixture @('-i',$file,'-af','atrim=end_sample=21600','-c:a','pcm_f32le',$reference)
        $before = (Get-FileHash -LiteralPath $file).Hash
        & $tests --audio-import $file $reference
        if ($LASTEXITCODE -or (Get-FileHash -LiteralPath $file).Hash -ne $before) { throw "Import verification failed for $file" }
    }
    & $tests --float-recording
    if ($LASTEXITCODE) { throw 'Float recording workflow failed' }
} finally {
    Pop-Location
    $env:SINGLE_EDITOR_MEDIA_CACHE_DIR = $oldCache
    $env:TEMP = $oldTemp
    $env:TMP = $oldTmp
}
