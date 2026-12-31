# make_atis_wavs.ps1 - make the ATIS voice clips with the Windows speech voice (David).
#
# The ATIS (airfield information on the ground) is not part of the repo's voice set: run this once on a
# Windows PC to write snd/rv_atis_*.ogg (or .wav), then copy them into the game's snd folder.
# Until they exist the game stays silent for those messages (no error).
#
# Usage (PowerShell 5 or 7, from the repo root):
#     powershell -ExecutionPolicy Bypass -File tools\make_atis_wavs.ps1
#     powershell -ExecutionPolicy Bypass -File tools\make_atis_wavs.ps1 -Voice Zira -Out snd
#
# It needs the ffmpeg on PATH (or -Ffmpeg <path>) to make Ogg Vorbis; with -NoFfmpeg it writes .wav files.

param(
    [string]$Out = "snd",
    [string]$Voice = "Microsoft David Desktop",
    [string]$Ffmpeg = "ffmpeg",
    [switch]$NoFfmpeg
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Speech

# the lines the ATIS says, name -> words (the same names as the game's radio lines)
$Lines = [ordered]@{
    "atis_weather_clear" = "Anvil information. Weather is clear. Ceiling unlimited. Visibility ten miles. Wind calm. Altimeter two nine nine two."
    "atis_weather_rain"  = "Anvil information. Weather is rain. Ceiling two thousand. Visibility three miles. Wind two seven zero at ten. Altimeter two nine nine two."
    "atis_weather_fog"   = "Anvil information. Weather is fog. Ceiling five hundred. Visibility one mile. Wind calm. Altimeter two nine nine two."
    "atis_runway"        = "Anvil information. Landing and departing runway zero eight. Wind zero nine zero at five. Altimeter two nine nine two. Advise on initial contact you have information alpha."
}

if (-not (Test-Path $Out)) { New-Item -ItemType Directory -Path $Out | Out-Null }
$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$picked = $voice.GetInstalledVoices() | Where-Object { $_.VoiceInfo.Name -like "*$Voice*" } | Select-Object -First 1
if (-not $picked) {
    Write-Warning "Voice '$Voice' is not installed; using the system default."
} else {
    $voice.SelectVoice($picked.VoiceInfo.Name)
}
Write-Host "ATIS voice: $($voice.Voice.Name)"

$useFfmpeg = (-not $NoFfmpeg) -and (Get-Command $Ffmpeg -ErrorAction SilentlyContinue)
$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(22050, [System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)

foreach ($name in $Lines.Keys) {
    $wav = Join-Path $Out ("rv_$name.wav")
    $voice.SetOutputToWaveFile($wav, $fmt)
    $voice.Speak($Lines[$name])
    $voice.SetOutputToNull()
    if ($useFfmpeg) {
        $ogg = Join-Path $Out ("rv_$name.ogg")
        & $Ffmpeg -y -loglevel error -i $wav -ac 1 -ar 22050 -c:a libvorbis -q:a 3 $ogg
        if ($LASTEXITCODE -eq 0) { Remove-Item $wav } else { Write-Warning "ffmpeg failed for $name; kept $wav" }
    }
}
$voice.Dispose()
Write-Host "ATIS clips written to $Out (copy them into the game's snd folder)."
