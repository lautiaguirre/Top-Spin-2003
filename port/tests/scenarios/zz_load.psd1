@{
    Description = "Pantalla de carga del partido (franja negra a la derecha)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "90000:A"; GAME_P2 = "90000:A" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_SHOTRANGE = "1-13/3"; TOPSPIN_SHOTOUTPUT = "300" }
    End         = "Menu@1:1500"
    TimeoutSec  = 30
    ShotEvery   = 300
}
