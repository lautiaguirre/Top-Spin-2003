# Lanza Top Spin para jugar en la tele por HDMI.
# Si la compu está en modo "Duplicar", pasa a "Solo segunda pantalla" mientras se juega (la tele queda como única
# pantalla: el juego se sincroniza con ella sola, sin trabas) y al salir del juego vuelve a "Duplicar".
# Si no hay tele conectada (o ya está en "Extender" / "Solo segunda pantalla"), solo abre el juego.
param([switch]$SoloProbar)   # -SoloProbar: cambia de pantalla, espera 8 s y vuelve, sin abrir el juego

$bin = Join-Path $PSScriptRoot 'bin'
$exe = Join-Path $bin 'TopSpin.exe'
$switch = Join-Path $env:WINDIR 'System32\DisplaySwitch.exe'

function Test-Duplicar {
    # Duplicar = varios monitores encendidos pero una sola pantalla para Windows
    $monitores = @(Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorConnectionParams -ErrorAction SilentlyContinue | Where-Object Active).Count
    Add-Type -AssemblyName System.Windows.Forms
    $pantallas = [System.Windows.Forms.Screen]::AllScreens.Count
    return ($monitores -ge 2 -and $pantallas -eq 1)
}

$cambie = $false
if (Test-Duplicar) {
    & $switch /external
    $cambie = $true
    Start-Sleep -Seconds 4   # la tele tarda unos segundos en volver a sincronizar la señal HDMI
}

try {
    if ($SoloProbar) { Start-Sleep -Seconds 8 }
    else {
        Start-Process -FilePath $exe -WorkingDirectory $bin | Out-Null
        # El juego se relanza solo al pasar del menú al partido (proceso nuevo): esperar hasta que no quede ninguno.
        Start-Sleep -Seconds 3
        $sinJuego = 0
        while ($sinJuego -lt 3) {
            Start-Sleep -Seconds 1
            if (Get-Process -Name TopSpin -ErrorAction SilentlyContinue) { $sinJuego = 0 } else { $sinJuego++ }
        }
    }
}
finally {
    if ($cambie) { & $switch /clone }
}
