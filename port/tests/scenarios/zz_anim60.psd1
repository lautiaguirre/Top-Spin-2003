@{
    Description = "Cinematicas sin input con el limitador por temporizador (pantallas que no son de 60 Hz) (comparar avance por cuadro vs tiempo)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "90000:A"; GAME_P2 = "90000:A" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_PACER = "timer" }
    End         = "Menu@1:1500"
    TimeoutSec  = 45
    ShotEvery   = 100000
}
