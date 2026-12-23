@{
    Description = "Cinematicas sin input a 30 fps (comparar avance por cuadro vs tiempo)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "90000:A"; GAME_P2 = "90000:A" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_SWAPINTERVAL = "2"; TOPSPIN_TIMERLOG = "1" }
    End         = "Menu@1:1500"
    TimeoutSec  = 45
    ShotEvery   = 60
}
